#include "Lowering.h"
#include "TemplateExpander.h"
#include "Lookup.h"
#include "WildcardSpecializer.h"
#include "ExternalSignature.h"
#include "ProgramEntry.h"
#include "DeclarationValidation.h"
#include "AttributeValidation.h"
#include "../Text/SourceModel.h"
#include "../ASM/AssemblyIndex.h"
#include "../Runtime/TypeRegistry.h"
#include <stdio.h>
#ifdef VOIDSCRIPT_COMPILE_PROFILE
#include <time.h>
#define VS_PHASE(name) do {clock_t now=clock();fprintf(stderr,"PROFILE %s %s %.3f\n",declaration.Name.CStr(),name,double(now-profileLast)/CLOCKS_PER_SEC);profileLast=now;} while(0)
#else
#define VS_PHASE(name) ((void)0)
#endif

namespace
{
using Text = AssemblyProgram::Text;
using I = AssemblyInstruction;
bool RegisterName(const Text& text)
{
    if (text.Length() < 2 || text[0] != 'r') return false;
    for (size_t i = 1; i < text.Length(); ++i) if (!VEUtils::IsDigit(text[i])) return false;
    return true;
}
bool Immediate(const Text& text)
{
    const auto tokens = Tokenizer::Tokenize(text);
    decltype(Tokenizer::Tokenize(text)) meaningful;
    for (const auto& token : tokens)
        if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile) meaningful.Add(token);
    size_t number = 0;
    if (meaningful.Count() && (meaningful[0].text.Equals(Text("-")) || meaningful[0].text.Equals(Text("+")))) number = 1;
    if (number < meaningful.Count() && meaningful[number].kind == Tokenizer::Token::Number)
    {
        if (meaningful.Count() == number + 1) return true;
        // Tokenizer retains numeric suffixes (and 0x payloads) as identifiers.
        if (meaningful.Count() == number + 2 && meaningful[number + 1].kind == Tokenizer::Token::Identifier) return true;
        if (meaningful.Count() == number + 3 && meaningful[number + 1].text.Equals(Text(".")) &&
            meaningful[number + 2].kind == Tokenizer::Token::Number) return true;
    }
    if (meaningful.Count() == 1)
        return meaningful[0].kind == Tokenizer::Token::Number || meaningful[0].kind == Tokenizer::Token::String ||
            meaningful[0].kind == Tokenizer::Token::Character || meaningful[0].text.Equals(Text("true")) || meaningful[0].text.Equals(Text("false")) || meaningful[0].text.Equals(Text("null"));
    if (meaningful.Count() == 2)
        return ((meaningful[0].text.Equals(Text("-")) || meaningful[0].text.Equals(Text("+"))) && meaningful[1].kind == Tokenizer::Token::Number) ||
            ((meaningful[0].text.Equals(Text("u")) || meaningful[0].text.Equals(Text("u8"))) &&
                (meaningful[1].kind == Tokenizer::Token::String || meaningful[1].kind == Tokenizer::Token::Character));
    return false;
}
Text QualifiedContainer(const Source* source,const IContainer& target)
{ Text name;if(source && FunctionLookup::CachedQualified(*source,target,name))return name;return DeclarationNames::Qualified(source,target); }
Text NumberName(const char* prefix, size_t number)
{
    char buffer[48]; snprintf(buffer, sizeof(buffer), "%llu", static_cast<unsigned long long>(number));
    Text result(prefix); result.Append(buffer); return result;
}
Text Tokens(const decltype(VariableDeclaration().TypeTokens)& tokens)
{
    Text result;
    for (const auto& token : tokens) result.Append(token.text.CStr(), token.text.Length());
    return result;
}
}

namespace
{
NodeLowerer::ErrorPosition ValidationPosition(const NodeDeclaration& declaration,const AssemblyProgram& program,const AssemblyValidator::Diagnostic& diagnostic)
{
    NodeLowerer::ErrorPosition position{&declaration,diagnostic.Source.Line?diagnostic.Source.Line:1,1};
    if(diagnostic.Instruction>=program.Code.Count())return position;
    auto op=program.Code[diagnostic.Instruction];auto generated=op.Generate();size_t end=0;while(end<generated.Length()&&generated[end]!=' '&&generated[end]!=';'&&generated[end]!=':')++end;
    const auto mnemonic=generated.Substring(0,end);size_t occurrence=0;
    for(size_t n=0;n<diagnostic.Instruction&&n<program.Origins.Count();++n)if(program.Origins[n].Line==diagnostic.Source.Line&&program.Code[n].Kind==op.Kind)++occurrence;
    const auto tokens=Tokenizer::Tokenize(declaration.Generate());
    for(size_t n=0;n<tokens.Count();++n)
    {
        if(static_cast<size_t>(tokens[n].line)+1!=position.Line||!tokens[n].text.Equals(mnemonic))continue;
        if(occurrence){--occurrence;continue;}
        position.Column=static_cast<size_t>(tokens[n].col)+1;size_t operand=0;int square=0,round=0;
        for(size_t p=n+1;p<tokens.Count();++p)
        {
            const auto& token=tokens[p];if(token.IsTrivia())continue;if(token.text.Equals(decltype(mnemonic)(";")))break;
            if(operand==diagnostic.Operand){position.Line=static_cast<size_t>(token.line)+1;position.Column=static_cast<size_t>(token.col)+1;return position;}
            if(token.text.Equals(decltype(mnemonic)("[")))++square;else if(token.text.Equals(decltype(mnemonic)("]")))--square;
            else if(token.text.Equals(decltype(mnemonic)("(")))++round;else if(token.text.Equals(decltype(mnemonic)(")")))--round;
            else if(!square&&!round&&token.text.Equals(decltype(mnemonic)(",")))++operand;
        }
        break;
    }
    return position;
}
}
class NodeLowerer::Builder
{
    friend class NodeLowerer;
    struct CachedBody
    {
        const NodeDeclaration* Declaration=nullptr;
        AssemblyProgram Body;
        VEUtils::Array<const NodeDeclaration*> Dependencies;
    };
    struct BodyCache
    {
        const Source* Symbols=nullptr;
        VEUtils::Array<CachedBody> Bodies;
    };
    static thread_local BodyCache* ActiveCache;
    class CacheScope
    {
        BodyCache _cache;
        BodyCache* _previous;
    public:
        explicit CacheScope(const Source& source):_previous(ActiveCache){_cache.Symbols=&source;ActiveCache=&_cache;}
        ~CacheScope(){ActiveCache=_previous;}
    };
    VEUtils::Array<const NodeDeclaration*> _dependencies;
    void Dependency(const NodeDeclaration* node)
    {for(const auto* old:_dependencies)if(old==node)return;_dependencies.Add(node);}

    struct Binding { Text Name, Operand; TypeInfo Type; bool Writable = false, Constant = false; };
    struct Argument { Text Name, Operand; bool Output = false; };
    const NodeDeclaration& _root;
    const NodeDeclaration* _sourceRoot=nullptr;
    const Source* _symbols=nullptr;
    size_t _sourceInstance=0;
    const IContainer* _owner = nullptr;
    const Specialization* _specialization = nullptr;
    AssemblyPreprocessor::Constants _constants;
    const Builder* _parent = nullptr;
    AssemblyProgram _program;
    AssemblyProgram _bodies; // Inlined ASM exec bodies, after the caller's ret.
    VEUtils::Array<Binding> _bindings;
    bool ImmediateValue(const Text& value)const{if(Immediate(value))return true;for(const auto& binding:_bindings)if(binding.Operand.Equals(value)&&binding.Constant)return true;return false;}
    Text _error;
    bool _hasBlueprintMembers=false;
    ErrorPosition _cursorPosition,_failurePosition;

    bool Fail(const char* message, const Text& detail = Text())
    { if (!_failurePosition.Declaration) _failurePosition=_cursorPosition; _error.Assign(message); _error.Append(detail.CStr()); return false; }
    void Emit(const char* instruction, const AssemblyProgram::Origin& origin)
    {
        Text source(instruction); I op;
        if (!op.TryParshe(source)) { _error.Assign("Cannot construct lowered instruction: "); _error.Append(instruction); return; }
        _program.Code.Add(static_cast<I&&>(op)); _program.Origins.Add(origin);
    }
    void EmitLabel(const Text& label, const AssemblyProgram::Origin& origin)
    { Text text = label; text.Append(":"); Emit(text.CStr(), origin); }
    void CopyValue(const Text& source, const Text& target, const AssemblyProgram::Origin& origin)
    {
        Text line(ImmediateValue(source) ? "move r0, " : "load r0, "); line.Append(source.CStr()); line.Append(";"); Emit(line.CStr(), origin);
        line.Assign("store r0, "); line.Append(target.CStr()); line.Append(";"); Emit(line.CStr(), origin);
    }
    Text Slot(const VariableDeclaration& declaration, const Text& display, bool input, bool output,const IContainer* context=nullptr)
    {
        AssemblyProgram::Slot slot;
        slot.Name = NumberName("__vs_slot", _program.Slots.Count()); slot.SourceName = display;
        slot.Type = _symbols ? FunctionLookup(*_symbols,context ? context : _sourceRoot).ResolveType(declaration.DeclaredType) : declaration.DeclaredType; slot.IsInput = input; slot.IsOutput = output;
        slot.IsReference = declaration.IsReference; slot.IsReadOnly = declaration.IsConst;
        slot.Declaration = &declaration;slot.IsAddressTaken=bool(declaration.Construct) || declaration.Type==VariableDeclaration::Kind::Local;
        const auto name = slot.Name; _program.Slots.Add(static_cast<AssemblyProgram::Slot&&>(slot)); return name;
    }
    bool AddBinding(const Text& name, const Text& operand, const TypeInfo& type, bool writable, bool constant=false)
    {
        for (const auto& binding : _bindings) if (binding.Name.Equals(name)) return Fail("Duplicate bound symbol: ", name);
        Binding binding; binding.Name = name; binding.Operand = operand; binding.Type = type; binding.Writable = writable; binding.Constant=constant;
        if(!_hasBlueprintMembers&&_symbols&&type.Type==TypeInfo::Kind::Graph){const auto resolved=FunctionLookup(*_symbols,_sourceRoot).ResolveType(type);if(resolved.SymbolId)_hasBlueprintMembers=reinterpret_cast<const IContainer*>(resolved.SymbolId)->BlueprintMembers.Count()!=0;}
        _bindings.Add(static_cast<Binding&&>(binding)); return true;
    }
    bool Operand(const Text& expression, const VariableDeclaration& parameter, Text& value,const IContainer* parameterContext=nullptr)
    {
        const auto tokens = Tokenizer::Tokenize(expression);
        Text normalized;
        VEUtils::Array<Tokenizer::Token> meaningful;
        for (const auto& token : tokens)
            if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
            { normalized.Append(token.text.CStr(), token.text.Length()); meaningful.Add(token); }
        for (const auto& binding : _bindings)
            if (binding.Name.Equals(normalized))
            {
                const auto actual=_symbols ? FunctionLookup(*_symbols,_sourceRoot).ResolveType(binding.Type) : binding.Type;
                const auto expected=_symbols ? FunctionLookup(*_symbols,parameterContext ? parameterContext : _sourceRoot).ResolveType(parameter.DeclaredType) : parameter.DeclaredType;
                const bool category=expected.AcceptsCategory(actual);
                if ((!category && !actual.Name.Equals(expected.Name)) || !actual.ArrayShape.Equals(expected.ArrayShape))
                    return Fail("Bound input type differs from parameter: ", parameter.Name);
                if (category && parameter.IsReference && !parameter.IsConst)
                    return Fail("Specialize mutable category reference before lowering: ",parameter.Name);
                if (actual.SymbolId && expected.SymbolId && actual.SymbolId != expected.SymbolId)
                    return Fail("Bound input type identity differs from parameter: ", parameter.Name);
                if (parameter.IsReference && !parameter.IsConst && !binding.Writable) return Fail("Mutable reference requires writable storage: ", normalized);
                value = binding.Operand; return true;
            }
        if (parameter.IsReference && !parameter.IsConst) return Fail("Mutable reference input is not a bound lvalue: ", expression);
        if (!Immediate(normalized)) return Fail("Input expression is not bound to a value; bind calls/fields first: ", expression);
        value = normalized; return true;
    }
    bool ReadAsm(const NodeDeclaration& node, const Text& instance, AssemblyProgram& output)
    {
        if (node.AssemblyVariables.Count()) return Fail("Bind assembly variable declarations before lowering: ", node.Name);
        output.Name = node.Name;
        if (node.AssemblyInstructions.Count())
        {
            output.Code = node.AssemblyInstructions;
            for (size_t i = 0; i < output.Code.Count(); ++i)
            { AssemblyProgram::Origin origin; origin.Node = node.Name; origin.Instance = instance; output.Origins.Add(origin); }
            return CheckAsm(node, output);
        }
        const auto text = node.Generate(); auto tokens = Tokenizer::Tokenize(text);
        bool directives=false;
        for (const auto& token:tokens) if (token.text.Equals(Text("#"))) directives=true;
        if (directives)
        {
            AssemblyPreprocessor::Constants constants;
            if (&node==&_root) constants=_constants;
            else
                for (size_t i=0;i<node.Fields.Count();++i)
                {
                    const auto* pin=node.GetField(i); const auto shape=pin->DeclaredType.ArrayShape;
                    if (shape.Length()>2 && shape[0]=='[' && shape[shape.Length()-1]==']')
                    {
                        size_t count=0; bool numeric=true;
                        for (size_t n=1;n+1<shape.Length();++n)
                        { if (!VEUtils::IsDigit(shape[n]) || count>(SIZE_MAX-static_cast<size_t>(shape[n]-'0'))/10) { numeric=false; break; } count=count*10+static_cast<size_t>(shape[n]-'0'); }
                        if (numeric) { AssemblyPreprocessor::Constant constant; constant.Name=pin->Name; constant.Name.Append(".Count"); constant.Value=count; constants.Add(constant); }
                    }
                }
            auto expanded=AssemblyPreprocessor::Expand(tokens,constants);
            if (!expanded.Success) return Fail("ASM preprocessing failed: ",expanded.Error);
            tokens=static_cast<decltype(tokens)&&>(expanded.Expanded);
        }
        int round = 0, square = 0, braces = 0; bool body = false, meaningful = false;
        Text statement; size_t line = 0;
        for (const auto& token : tokens)
        {
            const char ch = token.kind == Tokenizer::Token::ControlChar && token.text.Length() == 1 ? token.text[0] : '\0';
            if (!body)
            {
                if (ch == '[') ++square; else if (ch == ']') --square;
                else if (!square && ch == '(') ++round; else if (!square && ch == ')') --round;
                else if (!square && !round && ch == '{') { body = true; braces = 1; }
                continue;
            }
            if (ch == '{') ++braces;
            if (ch == '}' && --braces == 0) { if (meaningful) return Fail("Unterminated ASM statement in ", node.Name); break; }
            if (!meaningful && !token.IsTrivia()) { line = static_cast<size_t>(token.line) + 1; _cursorPosition={&node,line,static_cast<size_t>(token.col)+1}; }
            statement.Append(token.text.CStr(), token.text.Length()); meaningful = meaningful || !token.IsTrivia();
            if (ch == '[') ++square; else if (ch == ']') --square;
            else if (ch == '(') ++round; else if (ch == ')') --round;
            if (!round && !square && braces == 1 && (ch == ';' || ch == ':'))
            {
                I op;
                if (!op.TryParshe(statement)) return Fail("Invalid ASM statement (not a fixed-ISA form): ", statement);
                output.Code.Add(static_cast<I&&>(op));
                AssemblyProgram::Origin origin; origin.Node = node.Name; origin.Instance = instance; origin.Line = line;
                output.Origins.Add(static_cast<AssemblyProgram::Origin&&>(origin));
                statement.Clear(); meaningful = false;
            }
        }
        if (!body) return Fail("ASM declaration has no body: ", node.Name);
        return CheckAsm(node, output);
    }
    bool CheckAsm(const NodeDeclaration& node, const AssemblyProgram& assembly)
    {
        for (size_t i = 0; i < node.Fields.Count(); ++i)
            if (const auto* field = node.GetField(i))
            {
                if (field->Type == VariableDeclaration::Kind::Parameter && RegisterName(field->Name))
                    return Fail("ASM parameter name collides with a register: ", field->Name);
                for (size_t j = 0; j < i; ++j)
                    if (const auto* previous = node.GetField(j)) if (previous->Name.Equals(field->Name)) return Fail("Duplicate ASM parameter: ", field->Name);
            }
        for (const auto& instruction : assembly.Code)
        {
            auto copy = instruction; unsigned long long minimum = 0, maximum = 0;
            if (!copy.GetExpectedParamiterCount(minimum, maximum) || copy.Paramiters.Count() < minimum || copy.Paramiters.Count() > maximum)
                return Fail("Malformed bound ASM instruction in ", node.Name);
            if (copy.Kind == I::Label)
                for (size_t i = 0; i < node.Fields.Count(); ++i)
                    if (const auto* field = node.GetField(i))
                        if (!field->DeclaredType.Name.Equals(Text("exec")) && field->Name.Equals(copy.Paramiters[0].ParamiterText))
                            return Fail("Bind ambiguous label/parameter name before lowering: ", field->Name);
        }
        return true;
    }
    bool SetupSlots()
    {
        // Capture concrete pin-array extents before generating any instructions.
        // A shared Count identifier unifies all array parameters using that size.
        const auto constant=[&](const Text& name,size_t count) -> bool
        {
            for (const auto& existing:_constants) if (existing.Name.Equals(name))
                return existing.Value==count ? true : Fail("Conflicting compile-time array count: ",name);
            AssemblyPreprocessor::Constant value; value.Name=name; value.Value=count; _constants.Add(value); return true;
        };
        if (_specialization)
            for (const auto& supplied:_specialization->ArrayCounts)
            {
                const VariableDeclaration* pin=nullptr;
                for (size_t i=0;i<_root.Fields.Count();++i) if (_root.GetField(i)->Name.Equals(supplied.Pin)) pin=_root.GetField(i);
                if (!pin || !pin->DeclaredType.IsArray()) return Fail("Array-count specialization names a non-array parameter: ",supplied.Pin);
                Text key=supplied.Pin; key.Append(".Count"); if (!constant(key,supplied.Count)) return false;
            }
        for (size_t i=0;i<_root.Fields.Count();++i)
        {
            const auto* pin=_root.GetField(i); const auto shape=pin->DeclaredType.ArrayShape;
            if (!shape.Length()) continue;
            if (shape.Length()<3 || shape[0]!='[' || shape[shape.Length()-1]!=']') continue;
            const auto extent=shape.Substring(1,shape.Length()-2);
            size_t count=0; bool numeric=true;
            for (size_t n=0;n<extent.Length();++n)
            { if (!VEUtils::IsDigit(extent[n]) || count>(SIZE_MAX-static_cast<size_t>(extent[n]-'0'))/10) { numeric=false; break; } count=count*10+static_cast<size_t>(extent[n]-'0'); }
            Text key=pin->Name; key.Append(".Count");
            if (numeric) { if (!constant(key,count)) return false; }
            else
            {
                const AssemblyPreprocessor::Constant* supplied=nullptr;
                for (const auto& value:_constants) if (value.Name.Equals(key)) supplied=&value;
                if (supplied)
                {
                    const size_t captured=supplied->Value;
                    bool identifier=VEUtils::IsLetter(extent[0]) || extent[0]=='_';
                    for (size_t n=1;n<extent.Length();++n) if (!VEUtils::IsLetterOrDigit(extent[n]) && extent[n]!='_') identifier=false;
                    if (!identifier) return Fail("Bind a concrete one-dimensional array shape before specialization: ",shape);
                    if (!constant(extent,captured)) return false;
                }
            }
        }
        // Resolve remaining arrays sharing a captured Count without inventing
        // a default size for unbound generic declarations.
        for (size_t i=0;i<_root.Fields.Count();++i)
        {
            const auto* pin=_root.GetField(i); const auto shape=pin->DeclaredType.ArrayShape;
            if (shape.Length()<3 || shape[0]!='[' || shape[shape.Length()-1]!=']') continue;
            const auto extent=shape.Substring(1,shape.Length()-2);
            for (size_t c=0;c<_constants.Count();++c) if (_constants[c].Name.Equals(extent))
            { const size_t count=_constants[c].Value; Text key=pin->Name; key.Append(".Count"); if (!constant(key,count)) return false; break; }
        }
        for (const auto& value:_constants)
        {
            AssemblyProgram::Constant captured; captured.Name=value.Name; captured.Value=value.Value; _program.Constants.Add(captured);
            if (!strchr(value.Name.CStr(),'.'))
            { if (_program.SpecializationKey.Length()) _program.SpecializationKey.Append("_"); _program.SpecializationKey.Append(value.Name.CStr()); _program.SpecializationKey.Append("_"); _program.SpecializationKey.Append(NumberName("",value.Value).CStr()); }
        }
        _program.Declaration = &_root;
        _program.IsPure = _root.IsPure;
        _program.CompilerValueOperation=unsigned(_root.CompilerValueOperation);
        _program.CompilerValueType=_root.CompilerValueType;
        if(_program.CompilerValueOperation){MemoryLayout::Info layout;if(MemoryLayout::Get(_program.CompilerValueType,_symbols,_owner,layout)){_program.CompilerValueType.NativeSize=layout.Size;_program.CompilerValueType.NativeAlignment=layout.Alignment;_program.CompilerValueManaged=layout.Managed;}}
        _program.HasImplicitEntry = _root.GetExecutionKind()!=NodeDeclaration::ExecutionKind::Explicit;
        _program.Attributes = _root.Attributes;
        int headerRound=0,headerSquare=0;
        for (const auto& token:Tokenizer::Tokenize(_root.Generate()))
        {
            if (token.text.Equals(Text("{")) && !headerRound && !headerSquare) break;
            if (token.text.Equals(Text("("))) ++headerRound; else if (token.text.Equals(Text(")"))) --headerRound;
            if (token.text.Equals(Text("["))) ++headerSquare; else if (token.text.Equals(Text("]"))) --headerSquare;
            if (!headerRound && !headerSquare)
            {
                if (token.text.Equals(Text("async"))) _program.IsAsync=true;
                if (token.text.Equals(Text("cpu")) || token.text.Equals(Text("gpu"))) _program.Target=token.text;
            }
        }
        if (_owner)
        {
            _program.Owner = QualifiedContainer(_symbols,*_owner);
            if(_root.Accessor!=NodeDeclaration::AccessorKind::None){const auto full=DeclarationNames::Qualified(_symbols,_root);if(full.Length()>_program.Owner.Length())_program.Name=full.Substring(_program.Owner.Length()+1);}
            if (_owner->GetKind() == IContainer::ContainerKind::Graph && _root.CompilerValueOperation==IContainer::ValueOperation::None)
            { _program.CompilerValueType=FunctionLookup(*_symbols,_owner).ResolveType(TypeInfo::FromName(_program.Owner.CStr())); _program.ReceiverType = _program.Owner; _program.ReceiverType.Append("Data"); _program.Receiver = Text("this"); }
            for (size_t i=0;i<_owner->Fields.Count();++i)
            {
                const auto* field=_owner->GetField(i);
                AssemblyProgram::Field bound; bound.Owner=_program.Owner;
                bound.IsGlobal=_owner->GetKind()==IContainer::ContainerKind::Library;
                bound.Name=bound.IsGlobal ? AssemblyProgram::GlobalName(bound.Owner,field->Name) : field->Name;
                bound.Type=_symbols?FunctionLookup(*_symbols,_owner).ResolveType(field->DeclaredType):field->DeclaredType; bound.IsReadOnly=field->IsConst; bound.Declaration=field;
                _program.Fields.Add(bound);
            }
        }
        const auto add = [&](const VariableDeclaration& field) -> bool
        {
            if (field.Type == VariableDeclaration::Kind::Parameter)
            {
                AssemblyProgram::Parameter parameter; parameter.Name=field.Name; parameter.Type=_symbols ? FunctionLookup(*_symbols,_sourceRoot).ResolveType(field.DeclaredType) : field.DeclaredType;
                Text key=field.Name; key.Append(".Count");
                for (const auto& value:_constants) if (value.Name.Equals(key))
                { parameter.Type.ArrayShape=Text("["); parameter.Type.ArrayShape.Append(NumberName("",value.Value).CStr()); parameter.Type.ArrayShape.Append("]"); }
                parameter.IsOutput=field.Flow==VariableDeclaration::Direction::Out;
                parameter.IsReference=field.IsReference; parameter.IsReadOnly=field.IsConst;
                parameter.Attributes=field.Attributes; parameter.Declaration=&field;
                parameter.HasDefault=field.HasDefault;
                if (field.Default) parameter.Default=Tokens(field.Default->Tokens);
                _program.Parameters.Add(static_cast<AssemblyProgram::Parameter&&>(parameter));
            }
            if (field.DeclaredType.Name.Equals(Text("exec"))) return true;
            const bool parameter = field.Type == VariableDeclaration::Kind::Parameter;
            if(_root.HasUnboundBody && field.Type==VariableDeclaration::Kind::Local && field.Construct)return true;
            if (field.DeclaredType.IsWildcard() && field.Type!=VariableDeclaration::Kind::Local && !field.DeclaredType.Format && !(parameter && (field.IsReference || field.Flow==VariableDeclaration::Direction::Out) && !field.DeclaredType.IsArray())) return Fail("Wildcard execution requires a reference/output parameter or concrete specialization: ", field.Name);
            if (!parameter && field.IsReference) return Fail("Bind local reference aliases before lowering: ", field.Name);
            const auto operand = Slot(field, field.Name, parameter && field.Flow == VariableDeclaration::Direction::In, parameter && field.Flow == VariableDeclaration::Direction::Out);
            Text key=field.Name; key.Append(".Count");
            for (const auto& value:_constants) if (value.Name.Equals(key))
            { auto& shape=_program.Slots[_program.Slots.Count()-1].Type.ArrayShape; shape=Text("["); shape.Append(NumberName("",value.Value).CStr()); shape.Append("]"); }
            return AddBinding(field.Name, operand, _program.Slots[_program.Slots.Count()-1].Type, !field.IsConst);
        };
        for (size_t i = 0; i < _root.Fields.Count(); ++i) if (const auto* field = _root.GetField(i)) if (!add(*field)) return false;
        for (const auto& local : _root.Locals) if (!add(local)) return false;
        for (const auto& field : _program.Fields)
        {
            const Text sourceName=field.Declaration ? field.Declaration->Name : field.Name;
            bool shadowed=false;
            for (const auto& binding : _bindings) if (binding.Name.Equals(sourceName)) shadowed=true;
            Text operand=field.IsGlobal ? field.Name : Text("this.");
            if (!field.IsGlobal) operand.Append(field.Name.CStr());
            if (!shadowed && !AddBinding(sourceName,operand,field.Type,!field.IsReadOnly)) return false;
            if (!AddBinding(operand,operand,field.Type,!field.IsReadOnly)) return false;
            if (field.IsGlobal)
            { Text qualified=field.Owner; qualified.Append("."); qualified.Append(sourceName.CStr()); if (!AddBinding(qualified,operand,field.Type,!field.IsReadOnly)) return false; }
        }
        return true;
    }
    bool InlineGraph(const NodeInstance& instance,const Text& prefix,const VEUtils::Array<Argument>& arguments,bool& handled)
    {
        handled=false; const auto& node=*instance.Node;
        if (node.Type!=NodeDeclaration::Node && node.Type!=NodeDeclaration::Macro) return true;
        // A graph value input invokes user Copy and destroys its temporary on
        // return. Scalar register remapping cannot implement that ownership.
        // Keep the real call boundary, where both backends apply the lifecycle.
        bool keepCall=false;
        if(node.Type==NodeDeclaration::Node && _symbols)
            for(size_t n=0;n<node.InputPins.Count();++n)
            {
                const auto* pin=node.GetInputPin(n);
                if(pin && !pin->IsReference && !pin->DeclaredType.Name.Equals(Text("exec")))
                {
                    const auto type=FunctionLookup(*_symbols,&node).ResolveType(pin->DeclaredType);
                    if(type.Type==TypeInfo::Kind::Graph && !type.IsArray() && !type.Format)keepCall=true;
                }
            }
        // Native lifecycle declarations are not empty script functions. Their
        // generated C++ member supplies construction/finalization semantics.
        for(const auto& section:node.Attributes)for(const auto& attribute:section.Attributes)
            if(attribute.Name.Equals(Text("NativeCppConstructor"))||attribute.Name.Equals(Text("NativeCppCopyConstructor"))||attribute.Name.Equals(Text("NativeCppDestructor")))return true;
        for (const Builder* parent=this;parent;parent=parent->_parent)
            if (parent->_sourceRoot==(instance.OriginalDeclaration ? instance.OriginalDeclaration : &node)) return Fail("Recursive node activation cannot be lowered: ",node.Name);
        const IContainer* owner=_symbols ? NodeLowerer::FindOwner(*_symbols,instance.OriginalDeclaration ? *instance.OriginalDeclaration : node) : nullptr;
        if (!owner && _owner) for (const auto& member:_owner->Declarations) if (member.Get()==&node) owner=_owner;
        // Ordinary this-method calls already have a typed direct-call boundary.
        // Keep it for impure nodes instead of duplicating whole command dispatchers
        // at every button/keyboard call site. Pure values and macro exec scopes inline.
        if(node.Type==NodeDeclaration::Node && !node.IsPure && node.NeedsImplicitExecutionPins() &&
            owner && owner->GetKind()==IContainer::ContainerKind::Graph && _program.ReceiverType.Length() &&
            _program.Owner.Equals(QualifiedContainer(_symbols,*owner)))keepCall=true;
        Specialization specialization;
        for (const auto& pin:instance.Pins) if (pin.HasArrayCount && pin.GetDeclaration())
        { ArrayCount count; count.Pin=pin.GetDeclaration()->Name; count.Count=pin.ArrayCount; specialization.ArrayCounts.Add(count); }
        AssemblyProgram body;Text error,qualified;
        // Only immutable source declarations without call-site specialization
        // share generated bodies. Every placement still receives fresh pins,
        // bindings, labels and storage below. The cache dies with this build.
        const bool cacheable=ActiveCache && ActiveCache->Symbols==_symbols && !specialization.ArrayCounts.Count() &&
            (!instance.OriginalDeclaration || instance.OriginalDeclaration==&node) && _symbols && FunctionLookup::CachedQualified(*_symbols,node,qualified);
        size_t cached=SIZE_MAX;
        if(cacheable)for(size_t n=0;n<ActiveCache->Bodies.Count();++n)if(ActiveCache->Bodies[n].Declaration==&node){cached=n;break;}
        Dependency(instance.OriginalDeclaration ? instance.OriginalDeclaration : &node);
        if(cached!=SIZE_MAX)
        {
            const auto& entry=ActiveCache->Bodies[cached];
            // Inlining a cached subtree must enforce the same ancestor guard
            // as walking all of its children, including indirect recursion.
            for(const auto* dependency:entry.Dependencies)
            {
                for(const Builder* parent=this;parent;parent=parent->_parent)
                    if(parent->_sourceRoot==dependency)return Fail("Recursive node activation cannot be lowered: ",dependency->Name);
                Dependency(dependency);
            }
            body=entry.Body;
        }
        else
        {
            Builder child(node,owner,&specialization,this,_symbols,instance.OriginalDeclaration);
            if (!child.Build(body,error)) { _failurePosition=child._failurePosition; return Fail("Cannot lower node body: ",error); }
            // Resolve nested pure link exits before redirecting this node's ret.
            if (!AssemblyOptimizer::ExpandLinks(body,error)) return Fail("Cannot expand nested node links: ",error);
            for(const auto* dependency:child._dependencies)Dependency(dependency);
            if(cacheable){CachedBody entry;entry.Declaration=&node;entry.Body=body;entry.Dependencies=child._dependencies;ActiveCache->Bodies.Add(static_cast<CachedBody&&>(entry));}
        }
        // Build/check the body first so retaining a call cannot bypass recursion validation.
        if(keepCall)return true;
        for (const auto& generated:body.DeclarationOwners) _program.DeclarationOwners.Add(generated);
        for (const auto& field:body.Fields) if (field.IsGlobal)
        {
            bool found=false; for (const auto& existing:_program.Fields) if (existing.Declaration==field.Declaration) found=true;
            if (!found) _program.Fields.Add(field);
        }
        if (!body.Code.Count() || body.Code[0].Kind!=I::Label) return Fail("Node body has no entry: ",node.Name);
        struct Remap { Text From,To; };
        VEUtils::Array<Remap> remap;
        for (const auto& slot:body.Slots)
        {
            Remap binding; binding.From=slot.Name;
            const Argument* argument=nullptr;
            if (slot.IsInput || slot.IsOutput) for (const auto& value:arguments) if (value.Name.Equals(slot.SourceName)) argument=&value;
            if ((slot.IsInput || slot.IsOutput) && !argument) return Fail("Inline parameter has no argument: ",slot.SourceName);
            if (argument && (slot.IsOutput || slot.IsReference)) binding.To=argument->Operand;
            else
            {
                auto local=slot; local.Name=prefix; local.Name.Append("_"); local.Name.Append(slot.Name.CStr());
                local.SourceName=instance.Name; local.SourceName.Append("."); local.SourceName.Append(slot.SourceName.CStr());
                local.IsInput=local.IsOutput=false; binding.To=local.Name; _program.Slots.Add(local);
                if (argument)
                { AssemblyProgram::Origin origin; origin.Node=node.Name; origin.Instance=instance.Name; CopyValue(argument->Operand,binding.To,origin); }
            }
            remap.Add(binding);
        }
        for(const auto& callback:body.Callbacks){auto copy=callback;copy.Symbol=prefix;copy.Symbol.Append("_");copy.Symbol.Append(callback.Symbol);remap.Add({callback.Symbol,copy.Symbol});_program.Callbacks.Add(copy);}
        for (const auto& callee:body.Callees)
        {
            auto copy=callee; copy.Symbol=prefix; copy.Symbol.Append("_"); copy.Symbol.Append(callee.Symbol.CStr());
            Remap binding; binding.From=callee.Symbol; binding.To=copy.Symbol; remap.Add(binding); _program.Callees.Add(copy);
        }
        // A node placement owns its parameter bindings and label namespace.
        // Pure placements link; implicit exec placements transfer to their entry.
        for (const auto& instruction:body.Code) if (instruction.Kind==I::Label)
        {
            Remap binding; binding.From=instruction.Paramiters[0].ParamiterText;
            binding.To=prefix; binding.To.Append("_label_"); binding.To.Append(binding.From.CStr()); remap.Add(binding);
        }
        if(node.Type==NodeDeclaration::Macro && instance.Receiver.Length())
        { Remap receiver;receiver.From=Text("this");receiver.To=instance.Receiver;remap.Add(receiver); }
        AssemblyNameIndex renamed(remap.Count());
        for(size_t n=0;n<remap.Count();++n)renamed.Add(remap[n].From,n);
        const auto mapped=[&](const Text& from) -> Text
        {
            const size_t exact=renamed.Find(from);if(exact!=SIZE_MAX)return remap[exact].To;
            // Preserve first-match prefix semantics, including nested .Data and
            // record members, without scanning every label/slot for each operand.
            size_t match=SIZE_MAX;
            for(size_t n=1;n<from.Length();++n)if(from[n]=='.')
            {const size_t candidate=renamed.Find(from.Substring(0,n));if(candidate<match)match=candidate;}
            if(match==SIZE_MAX)return from;
            Text value=remap[match].To;value.Append(from.Substring(remap[match].From.Length()).CStr());return value;
        };
        const bool pure=node.GetExecutionKind()==NodeDeclaration::ExecutionKind::Pure;
        const Text entry=mapped(body.Code[0].Paramiters[0].ParamiterText);
        Text continuation=prefix; continuation.Append("_then");
        AssemblyProgram::Origin callOrigin; callOrigin.Node=node.Name; callOrigin.Instance=instance.Name;
        Text dispatch(pure ? "link " : "jump "); dispatch.Append(entry.CStr()); dispatch.Append(";"); Emit(dispatch.CStr(),callOrigin);
        EmitLabel(continuation,callOrigin);
        for (size_t i=0;i<body.Code.Count();++i)
        {
            auto instruction=body.Code[i];
            for (auto& argument:instruction.Paramiters) argument.ParamiterText=mapped(argument.ParamiterText);
            if (!pure && instruction.Kind==I::Return)
            { instruction.Kind=I::Jump; I::Paramiter target; target.ParamiterText=continuation; instruction.Paramiters.Add(target); }
            auto origin=body.Origins[i]; Text path=instance.Name;
            if (origin.Instance.Length()) { path.Append("."); path.Append(origin.Instance.CStr()); }
            origin.Instance=path; _bodies.Code.Add(instruction); _bodies.Origins.Add(origin);
        }
        _program.PureInlines+=body.PureInlines+(pure ? 1 : 0); handled=true; return true;
    }
    bool Inline(const NodeInstance& instance, size_t index)
    {
        const auto& node = *instance.Node;
        const auto* declaring=_symbols ? NodeLowerer::FindOwner(*_symbols,instance.OriginalDeclaration ? *instance.OriginalDeclaration : node) : _owner;
        if(declaring && declaring->GetKind()==IContainer::ContainerKind::Graph && !instance.Receiver.Length() && (!_program.ReceiverType.Length() || !_program.Owner.Equals(QualifiedContainer(_symbols,*declaring))))return Fail("Graph member requires an explicit instance: ",node.Name);
        Text contractError;
        if (!ExternalSignature::Validate(instance.OriginalDeclaration ? *instance.OriginalDeclaration : node,contractError)) return Fail("",contractError);
        bool generic=false; for (size_t p=0;p<node.Pins.Count();++p) if (node.GetPin(p)->DeclaredType.IsWildcard()) generic=true;
        if (generic && !instance.ErasedWildcardCall)
        {
            WildcardSpecializer::Bindings types;
            for (const auto& pin:instance.Pins) if (pin.GetDeclaration() && pin.GetDeclaration()->DeclaredType.IsWildcard()) types.Add(pin.Wildcard);
            const auto specialized=WildcardSpecializer::Generate(node,types);
            if (!specialized.Success) return Fail("Cannot specialize node instance: ",specialized.Error);
            if (specialized.NeedsRuntimeDispatch) return Fail("Runtime Wildcard dispatch is not defined by the current VoidAssembly rules: ",node.Name);
            _program.DeclarationOwners.Add(specialized.Declaration);
            NodeInstance concrete; concrete.Bind(static_cast<NodeDeclaration*>(specialized.Declaration.Get()));
            concrete.Name=instance.Name; concrete.CallName=instance.CallName;concrete.Receiver=instance.Receiver; concrete.Attributes=instance.Attributes;
            concrete.OriginalDeclaration=instance.OriginalDeclaration ? instance.OriginalDeclaration : &node;
            concrete.ErasedWildcardCall=WildcardSpecializer::CanRunErased(*concrete.Node);
            for (size_t p=0;p<instance.Pins.Count();++p)
            {
                concrete.Pins[p].Expression=instance.Pins[p].Expression; concrete.Pins[p].Attributes=instance.Pins[p].Attributes;
                concrete.Pins[p].HasArrayCount=instance.Pins[p].HasArrayCount; concrete.Pins[p].ArrayCount=instance.Pins[p].ArrayCount;
            }
            return Inline(concrete,index);
        }
        if (!node.HasValidExecutionPins()) return Fail("Invalid execution pins in ", node.Name);
        if (node.GetExecutionKind() == NodeDeclaration::ExecutionKind::Explicit) return Fail("Bind explicit exec/callback connections before lowering instance: ", instance.Name);
        VEUtils::Array<Argument> arguments;
        VEUtils::Array<Binding> outputs;
        for (size_t p = 0; p < instance.Pins.Count(); ++p)
        {
            const auto* declaration = instance.Pins[p].GetDeclaration();
            if (!declaration || p >= node.Pins.Count() || node.Pins[p].Get() != declaration) return Fail("Stale instance pins in ", instance.Name);
            if (declaration->DeclaredType.IsWildcard() && !instance.ErasedWildcardCall) return Fail("Specialize Wildcard before lowering: ", declaration->Name);
            Argument argument; argument.Name = declaration->Name;
            for (const auto& previous : arguments) if (previous.Name.Equals(argument.Name)) return Fail("Duplicate bound parameter: ", argument.Name);
            if (declaration->Flow == VariableDeclaration::Direction::In)
            {
                Text expression = instance.Pins[p].Expression;
                if (!expression.Length() && declaration->HasDefault && declaration->Default) expression = Tokens(declaration->Default->Tokens);
                if (!Operand(expression, *declaration, argument.Operand,instance.OriginalDeclaration ? instance.OriginalDeclaration : &node)) return false;
            }
            else
            {
                if (declaration->IsReference) return Fail("Bind reference-return alias before lowering: ", declaration->Name);
                Text display = instance.Name; display.Append("."); display.Append(declaration->Name.CStr());
                argument.Operand = Slot(*declaration, display, false, false,instance.OriginalDeclaration ? instance.OriginalDeclaration : &node); argument.Output = true;
                Binding output; output.Name = display; output.Operand = argument.Operand; output.Type = declaration->DeclaredType;
                outputs.Add(static_cast<Binding&&>(output));
            }
            arguments.Add(static_cast<Argument&&>(argument));
        }
        if (instance.Pins.Count() != node.Pins.Count()) return Fail("Stale instance pin count in ", instance.Name);
        const auto prefix = NumberName("__vs_node", index);
        AssemblyProgram::Origin origin; origin.Node = node.Name; origin.Instance = instance.Name.Length() ? instance.Name : prefix;
        Text entry = prefix; entry.Append("_entry");
        if (node.Type == NodeDeclaration::Assembly && !instance.Receiver.Length() && node.CompilerValueOperation==IContainer::ValueOperation::None && !(declaring && declaring->GetKind()==IContainer::ContainerKind::Graph))
        {
            AssemblyProgram assembly;
            if (!ReadAsm(node, origin.Instance, assembly)) return false;
            for(size_t p=0;p<node.Pins.Count();++p)
            {
                const auto* formal=node.GetPin(p);
                if(formal->Flow==VariableDeclaration::Direction::In && !formal->IsReference && (formal->DeclaredType.Format || formal->DeclaredType.IsArray()))
                    return Fail("Inline ASM aggregate inputs require '&'; use an explicit value-copy function boundary for: ",formal->Name);
            }
            // Taking an input's address must retain its by-value copy, including
            // literal arguments. Addressed outputs remain actual memory slots.
            for(size_t p=0;p<arguments.Count();++p)
            {
                const auto* formal=node.GetPin(p);bool addressed=false;Text suffix=formal->Name;suffix.Append(".Data");
                for(const auto& op:assembly.Code)for(const auto& parameter:op.Paramiters)if(parameter.ParamiterText.Equals(suffix))addressed=true;
                if(addressed && formal->Flow==VariableDeclaration::Direction::In && !formal->IsReference)
                {
                    Text display=prefix;display.Append("_address_");display.Append(formal->Name.CStr());
                    const Text local=Slot(*formal,display,false,false,instance.OriginalDeclaration ? instance.OriginalDeclaration : &node);
                    _program.Slots[_program.Slots.Count()-1].IsReadOnly=false;_program.Slots[_program.Slots.Count()-1].IsAddressTaken=true;
                    CopyValue(arguments[p].Operand,local,origin);arguments[p].Operand=local;
                }
            }

            const IContainer* assemblyOwner=_symbols ? NodeLowerer::FindOwner(*_symbols,instance.OriginalDeclaration ? *instance.OriginalDeclaration : node) : _owner;
            if (assemblyOwner && assemblyOwner->GetKind()==IContainer::ContainerKind::Library)
            {
                const Text owner=QualifiedContainer(_symbols,*assemblyOwner);
                for (size_t f=0;f<assemblyOwner->Fields.Count();++f)
                {
                    const auto* field=assemblyOwner->GetField(f); bool shadowed=false;
                    for (const auto& argument:arguments) if (argument.Name.Equals(field->Name)) shadowed=true;
                    const Text symbol=AssemblyProgram::GlobalName(owner,field->Name);
                    if (!shadowed) for (auto& op:assembly.Code) if (op.Kind!=I::Label)
                        for (size_t p=0;p<op.Paramiters.Count();++p)
                            if (!(op.Kind==I::Call && p==0) && !(op.Kind==I::Jump && p+1==op.Paramiters.Count()) && op.Kind!=I::Link)
                            {
                                auto& text=op.Paramiters[p].ParamiterText;
                                if(text.Equals(field->Name))text=symbol;
                                else if(text.Length()>field->Name.Length() && (text[field->Name.Length()]=='.'||text[field->Name.Length()]=='[') && text.Substring(0,field->Name.Length()).Equals(field->Name))
                                {Text mapped=symbol;mapped.Append(text.Substring(field->Name.Length()));text=static_cast<Text&&>(mapped);}
                            }
                    bool found=false; for (const auto& existing:_program.Fields) if (existing.Declaration==field) found=true;
                    if (!found) { AssemblyProgram::Field global; global.Name=symbol; global.Owner=owner; global.IsGlobal=true; global.Type=FunctionLookup(*_symbols,assemblyOwner).ResolveType(field->DeclaredType); global.IsReadOnly=field->IsConst; global.Declaration=field; _program.Fields.Add(global); }
                }
            }
            if (!assembly.Code.Count() || (assembly.Code[assembly.Code.Count() - 1].Kind != I::Return && assembly.Code[assembly.Code.Count() - 1].Kind != I::Trap))
                return Fail("Missing ret at end of inline ASM body: ", node.Name);
            const bool pure=node.GetExecutionKind()==NodeDeclaration::ExecutionKind::Pure;
            Text continuation=prefix; continuation.Append("_then");
            Text dispatch(pure ? "link " : "jump "); dispatch.Append(entry.CStr()); dispatch.Append(";"); Emit(dispatch.CStr(),origin);
            EmitLabel(continuation,origin);
            I entryLabel; Text entryText=entry; entryText.Append(":"); entryLabel.TryParshe(entryText);
            _bodies.Code.Add(entryLabel); _bodies.Origins.Add(origin);
            for (size_t i = 0; i < assembly.Code.Count(); ++i)
            {
                auto op = assembly.Code[i];
                bool immediateLoad = false;
                if (op.Kind == I::Call) return Fail("Bind/expand nested ASM calls before inlining: ", node.Name);
                if (!pure && op.Kind==I::Return)
                { op.Kind=I::Jump; I::Paramiter destination; destination.ParamiterText=continuation; op.Paramiters.Add(destination); }
                for (size_t p = 0; p < op.Paramiters.Count(); ++p)
                {
                    auto& value = op.Paramiters[p].ParamiterText;
                    bool label = false;
                    for (const auto& candidate : assembly.Code)
                        if (candidate.Kind == I::Label && candidate.Paramiters[0].ParamiterText.Equals(value))
                        {
                            Text renamed = prefix; renamed.Append("_label_"); renamed.Append(value.CStr()); value = static_cast<Text&&>(renamed); label = true; break;
                        }
                    if (!label)
                        for (const auto& argument : arguments)
                        {
                            if (argument.Name.Equals(value))
                            {
                                if (op.Kind == I::Load && p == 1 && ImmediateValue(argument.Operand)) immediateLoad = true;
                                value = argument.Operand; break;
                            }
                            if (value.Length()>argument.Name.Length() && (value[argument.Name.Length()]=='.'||value[argument.Name.Length()]=='[') &&
                                value.Substring(0,argument.Name.Length()).Equals(argument.Name))
                            {
                                Text member=argument.Operand; member.Append(value.Substring(argument.Name.Length()).CStr());
                                value=member; break;
                            }
                        }
                }
                // A formal input can bind either storage or an immediate. Only
                // storage is addressable; immediate specialization is a move.
                if (immediateLoad) op.Kind = I::Move;
                auto& output = _bodies;
                output.Code.Add(static_cast<I&&>(op)); output.Origins.Add(assembly.Origins[i]);
            }
        }
        else
        {
            bool handled=false;
            if (node.LiteralBaseField.IsEmpty() && (!instance.Receiver.Length() || node.Type==NodeDeclaration::Macro) && !InlineGraph(instance,prefix,arguments,handled)) return false;
            if (!handled)
            {
            Text symbol;
            for (const auto& callee : _program.Callees) if (callee.Declaration == &node) symbol = callee.Symbol;
            if (!symbol.Length())
            {
                AssemblyProgram::Callee callee;
                callee.Symbol = NumberName("__vs_callee", _program.Callees.Count()); callee.Declaration = &node;
                callee.TargetDeclaration=instance.OriginalDeclaration ? instance.OriginalDeclaration : &node;
                callee.DisplayName = instance.CallName.Length() ? instance.CallName : node.Name;
                callee.IsPure=node.IsPure;
                const auto* calleeOwner=_symbols ? NodeLowerer::FindOwner(*_symbols,*callee.TargetDeclaration) : _owner;
                if(calleeOwner && calleeOwner->GetKind()==IContainer::ContainerKind::Graph && node.CompilerValueOperation==IContainer::ValueOperation::None)
                {
                    callee.Owner=QualifiedContainer(_symbols,*calleeOwner);callee.HasReceiver=true;
                    if(!instance.Receiver.Length() && (!_program.ReceiverType.Length() || !_program.Owner.Equals(callee.Owner)))return Fail("Graph member requires an explicit instance: ",callee.DisplayName);
                }
                symbol = callee.Symbol; _program.Callees.Add(static_cast<AssemblyProgram::Callee&&>(callee));
            }
            Text call("call "); call.Append(symbol.CStr());
            for (const auto& callee:_program.Callees) if (callee.Symbol.Equals(symbol) && callee.HasReceiver) {call.Append(", ");call.Append(instance.Receiver.Length() ? instance.Receiver.CStr() : "this");}
            for (const auto& argument : arguments) { call.Append(", "); call.Append(argument.Operand.CStr()); }
            call.Append(";"); Emit(call.CStr(), origin);
            }
        }
        for (const auto& output : outputs)
            if (instance.Name.Length() && !AddBinding(output.Name, output.Operand, output.Type, false)) return false;
        return !_error.Length();
    }
    bool BlueprintPath(Text& path)
    {
        if(!_symbols||!_hasBlueprintMembers||!strchr(path.CStr(),'.'))return true;
        for(size_t pass=0;pass<32;++pass)
        {
            const Binding* root=nullptr;
            for(const auto& binding:_bindings)if(path.Length()>binding.Name.Length()&&path[binding.Name.Length()]=='.'&&path.Substring(0,binding.Name.Length()).Equals(binding.Name))if(!root||binding.Name.Length()>root->Name.Length())root=&binding;
            if(!root)return true;
            const auto type=FunctionLookup(*_symbols,_sourceRoot).ResolveType(root->Type);
            if(!type.SymbolId||type.Type!=TypeInfo::Kind::Graph)return true;
            const auto* owner=reinterpret_cast<const IContainer*>(type.SymbolId);bool changed=false;
            for(const auto& alias:owner->BlueprintMembers)
            {
                Text prefix=root->Name;prefix.Append(".");prefix.Append(alias.Name);prefix.Append(".");
                if(path.Length()<=prefix.Length()||!path.Substring(0,prefix.Length()).Equals(prefix))continue;
                size_t end=prefix.Length();while(end<path.Length()&&path[end]!='.'&&path[end]!='[')++end;
                Text replaced=root->Name;replaced.Append(".");replaced.Append(alias.Prefix);replaced.Append(path.Substring(prefix.Length(),end-prefix.Length()));replaced.Append(alias.Suffix);replaced.Append(path.Substring(end));path=replaced;changed=true;break;
            }
            if(!changed)return true;
        }
        return Fail("Recursive blueprint member path: ",path);
    }
    bool SourceValue(const Text& expression,Text& value,FunctionLookup::Argument& type)
    {
        Text normalized;
        for (const auto& token:Tokenizer::Tokenize(expression)) if (!token.IsTrivia() && token.kind!=Tokenizer::Token::EndOfFile) normalized.Append(token.text.CStr());
        // Text literals are readonly array values, just like field initializers.
        // Materialize typed storage once so references/count captures use the
        // existing array path instead of inventing an instruction operand kind.
        const auto textTokens=Tokenizer::Tokenize(expression);VEUtils::Array<Tokenizer::Token> literalTokens;
        for(const auto& token:textTokens)if(!token.IsTrivia()&&token.kind!=Tokenizer::Token::EndOfFile)literalTokens.Add(token);
        const size_t textIndex=literalTokens.Count()==2&&literalTokens[0].kind==Tokenizer::Token::Identifier?1:0;
        if(textIndex<literalTokens.Count()&&literalTokens[textIndex].kind==Tokenizer::Token::String&&literalTokens.Count()==textIndex+1)
        {
            for(const auto& binding:_bindings)if(binding.Name.Equals(normalized)){value=normalized;type.Type=binding.Type;type.IsLValue=true;type.IsReadOnly=true;return true;}
            const bool wide=textIndex&&literalTokens[0].text.Equals(Text("u"));
            if(textIndex&&!wide&&!literalTokens[0].text.Equals(Text("u8")))return Fail("Unknown text literal prefix: ",literalTokens[0].text);
            Text declaration(wide?"const char16[count] __text = ":"const char8[count] __text = ");declaration.Append(expression);declaration.Append(";");
            Source::Anchor anchor;Text error;if(!SourceModel::CreateMember(declaration,anchor,error))return Fail("Cannot materialize text literal: ",error);
            auto* field=static_cast<VariableDeclaration*>(anchor.Get());field->Type=VariableDeclaration::Kind::Local;
            VariableDeclaration::Value decoded;const VariableDeclaration::Value* output=nullptr;
            if(!CompositeInitializer::NormalizeText(field->DeclaredType,field->Default.Get(),decoded,output,error))return Fail("Invalid text literal: ",error);
            auto normalizedValue=VEUtils::SharedObject<VariableDeclaration::Value>(new VariableDeclaration::Value(*output));normalizedValue->Tokens=field->Default->Tokens;field->Default=normalizedValue;
            _program.DeclarationOwners.Add(anchor);const auto storage=Slot(*field,Text("text literal"),false,false,_sourceRoot);value=normalized;
            type.Type=field->DeclaredType;type.IsLValue=true;type.IsReadOnly=true;return AddBinding(normalized,storage,type.Type,false);
        }
        if(!BlueprintPath(normalized))return false;
        bool lazy=false;if(!FlowPureValue(normalized,value,type,lazy))return false;if(lazy)return true;
        if (strchr(normalized.CStr(),'('))
        {
            if (!SourceCall(normalized,Text(),true,value)) return false;
            for (const auto& binding:_bindings) if (binding.Name.Equals(value))
            { type.Type=binding.Type; type.IsLValue=!binding.Constant; type.IsReadOnly=!binding.Writable; return true; }
            return Fail("Nested call output has no typed binding: ",value);
        }
        for (const auto& binding:_bindings) if (binding.Name.Equals(normalized))
        { value=normalized; type.Type=binding.Type; type.IsLValue=!binding.Constant; type.IsReadOnly=!binding.Writable; return true; }
        if(_symbols)
        {
            const auto callbacks=FunctionLookup(*_symbols,_sourceRoot).Collect(normalized.CStr());
            if(callbacks.Count()==1 && callbacks[0].GetNode()->Type!=NodeDeclaration::Event)
            {
                const auto* target=callbacks[0].GetNode();const auto* owner=NodeLowerer::FindOwner(*_symbols,*target);
                if(!owner || (owner->GetKind()!=IContainer::ContainerKind::Library && owner->GetKind()!=IContainer::ContainerKind::Graph))return Fail("Native delegate callback requires a library or graph node: ",normalized);
                if(owner->GetKind()==IContainer::ContainerKind::Graph && !_program.ReceiverType.Length())return Fail("Bind instance callbacks inside their graph constructor/node: ",normalized);

                AssemblyProgram::Callback callback;callback.Symbol=NumberName("__vs_callback",_program.Callbacks.Count());callback.Name=target->Name;callback.Owner=callbacks[0].QualifiedName.Substring(0,callbacks[0].QualifiedName.Length()-target->Name.Length()-1);callback.Declaration=target;if(owner->GetKind()==IContainer::ContainerKind::Graph)callback.Receiver=Text("this");_program.Callbacks.Add(callback);
                value=callback.Symbol;type.Type=TypeInfo::FromName("Event");type.IsLValue=true;type.IsReadOnly=true;return AddBinding(value,value,type.Type,false);
            }
        }
        // A literal has no storage or scope dependencies. Infer its type using
        // the same parser as VASM without manufacturing a probe function.
        if(AssemblyValidator::TryLiteralType(normalized,type.Type))
        {type.IsLValue=false;type.IsReadOnly=true;value=normalized;return true;}
        // A structural path retains the lexical binding of its root field.
        bool mappedStorage=false;
        for(const auto& binding:_bindings)
            if(normalized.Length()>binding.Name.Length() && (normalized[binding.Name.Length()]=='.'||normalized[binding.Name.Length()]=='[') && normalized.Substring(0,binding.Name.Length()).Equals(binding.Name))
            {Text mapped=binding.Operand;mapped.Append(normalized.Substring(binding.Name.Length()));normalized=static_cast<Text&&>(mapped);mappedStorage=true;break;}
        if(strchr(normalized.CStr(),'['))
        {
            Text expanded;size_t at=0;
            while(at<normalized.Length())
            {
                if(normalized[at]!='['){expanded.Append(normalized.CStr()+at,1);++at;continue;}
                expanded.Append("[");size_t end=at+1;while(end<normalized.Length() && normalized[end]!=']')++end;
                const auto index=normalized.Substring(at+1,end-at-1);bool found=false;
                for(const auto& binding:_bindings)if(binding.Name.Equals(index)){expanded.Append(binding.Operand);found=true;break;}
                if(!found)expanded.Append(index);if(end<normalized.Length())expanded.Append("]");at=end+1;
            }
            normalized=static_cast<Text&&>(expanded);
        }
        for(const auto& binding:_bindings)if(binding.Name.Equals(normalized))
        {value=binding.Operand;type.Type=binding.Type;type.IsLValue=!binding.Constant;type.IsReadOnly=!binding.Writable;return true;}
        // Use the canonical operand resolver for literals and qualified fields.
        AssemblyProgram probe;
        // Value resolution needs declarations, not a deep copy of every
        // instruction already emitted into the growing function.
        probe.Owner=_program.Owner;probe.ReceiverType=_program.ReceiverType;
        if(mappedStorage){probe.Slots=_program.Slots;for(auto& slot:probe.Slots)slot.SourceName.Clear();probe.Parameters=_program.Parameters;}
        probe.Fields=_program.Fields;probe.Callees=_program.Callees;probe.Callbacks=_program.Callbacks;
        probe.ExecOutputs=_program.ExecOutputs;probe.Constants=_program.Constants;
        Text statement(Immediate(normalized) ? "move r99," : "load r99,"); statement.Append(normalized.CStr()); statement.Append(";");
        I op; if (!op.TryParshe(statement)) return Fail("Invalid input expression: ",normalized);
        probe.Code.Add(op); probe.Origins.Add({}); AssemblyValidator::Context context; context.Symbols=_symbols; context.Owner=_owner;context.Scope=_sourceRoot;
        auto result=AssemblyValidator::Resolve(probe,context);
        if(result.Success){if(probe.Code[0].Paramiters[1].Operand==I::OperandKind::Value)probe.Code[0].Kind=I::Move;result=AssemblyValidator::Validate(probe,context);}
        if (!result.Success) { Text detail=normalized; detail.Append(" - "); detail.Append(result.Failure.Message.CStr()); return Fail("Cannot resolve high-level value: ",detail); }
        const auto& operand=probe.Code[0].Paramiters[1]; type.Type=operand.DefincionType;
        type.IsLValue=operand.Operand==I::OperandKind::Variable; type.IsReadOnly=operand.IsReadOnly;
        if ((type.IsLValue || operand.Operand==I::OperandKind::Value) && !AddBinding(normalized,normalized,type.Type,type.IsLValue&&!type.IsReadOnly,operand.Operand==I::OperandKind::Value)) return false;
        value=normalized; return true;
    }
    bool SourceCall(const Text& expression,const Text& requestedName,bool wantValue,Text& value)
    {
        if (!_symbols) return Fail("High-level calls require the source symbol catalogue.");
        VEUtils::Array<Tokenizer::Token> tokens;
        for (const auto& token:Tokenizer::Tokenize(expression)) if (!token.IsTrivia() && token.kind!=Tokenizer::Token::EndOfFile) tokens.Add(token);
        size_t open=0; Text name;
        while (open<tokens.Count() && !tokens[open].text.Equals(Text("("))) name.Append(tokens[open++].text.CStr());
        if (!name.Length() || open==tokens.Count()) return Fail("Expected a node call: ",expression);
        if(!BlueprintPath(name))return false;
        FunctionLookup::Arguments types; VEUtils::Array<Text> arguments; Text argument; int depth=0; size_t close=open;
        for (size_t i=open+1;i<tokens.Count();++i)
        {
            const auto& token=tokens[i].text;
            if (!depth && (token.Equals(Text(",")) || token.Equals(Text(")"))))
            {
                if (argument.Length())
                { Text bound; FunctionLookup::Argument type; if (!SourceValue(argument,bound,type)) return false; arguments.Add(bound); types.Add(type); argument.Clear(); }
                else if (token.Equals(Text(","))) return Fail("Missing call argument: ",name);
                if (token.Equals(Text(")"))) { close=i; break; }
                continue;
            }
            if (token.Equals(Text("(")) || token.Equals(Text("["))) ++depth;
            else if (token.Equals(Text(")")) || token.Equals(Text("]"))) --depth;
            argument.Append(token.CStr());
        }
        if (close==open) return Fail("Unclosed node call: ",name);
        Text member, memberPath;
        if (close+1<tokens.Count())
        {
            if (close+2>=tokens.Count() || !tokens[close+1].text.Equals(Text("."))) return Fail("Unsupported call suffix: ",expression);
            member=tokens[close+2].text; for(size_t i=close+3;i<tokens.Count();++i)memberPath.Append(tokens[i].text);
        }
        Text receiver;
        // A property accessor belongs to the property scope, while its receiver
        // is the enclosing graph instance (v.XY.get(), not a graph named v.XY).
        size_t accessorDot=name.Length();while(accessorDot&&name[accessorDot-1]!='.')--accessorDot;
        const auto accessor=name.Substring(accessorDot);
        if(accessorDot&&(accessor.Equals(Text("get"))||accessor.Equals(Text("set"))))
        {
            const auto path=name.Substring(0,accessorDot-1);size_t propertyDot=path.Length();while(propertyDot&&path[propertyDot-1]!='.')--propertyDot;
            if(propertyDot)
            {
                const auto object=path.Substring(0,propertyDot-1),property=path.Substring(propertyDot);
                for(const auto& binding:_bindings)if(binding.Name.Equals(object))
                {
                    const auto type=FunctionLookup(*_symbols,_sourceRoot).ResolveType(binding.Type);
                    if(type.Type!=TypeInfo::Kind::Graph||!type.SymbolId)break;
                    const auto* owner=reinterpret_cast<const IContainer*>(type.SymbolId);bool found=false;
                    for(const auto& item:owner->Properties){const auto* declared=static_cast<const PropertyDeclaration*>(item.Get());if(declared->Name.Equals(property))found=true;}
                    if(!found)break;
                    if(!binding.Writable)return Fail("Graph property access requires a mutable receiver: ",object);
                    receiver=binding.Operand;name=type.Name;name.Append(".");name.Append(property);name.Append(".");name.Append(accessor);break;
                }
            }
        }
        size_t memberDot=name.Length();while(memberDot && name[memberDot-1]!='.')--memberDot;
        if(memberDot)
        {
            const Text base=name.Substring(0,memberDot-1);
            for(const auto& binding:_bindings)if(binding.Name.Equals(base))
            {
                auto type=FunctionLookup(*_symbols,_sourceRoot).ResolveType(binding.Type);
                if(type.Type!=TypeInfo::Kind::Graph)
                {
                    Text qualified=type.Name;qualified.Append(".");qualified.Append(name.Substring(memberDot));
                    const auto members=FunctionLookup(*_symbols,_sourceRoot).Collect(qualified.CStr());bool instanceMember=false;
                    for(const auto& candidate:members)if(candidate.GetNode()->Pins.Count()&&candidate.GetNode()->GetPin(0)->Name.Equals(Text("this")))instanceMember=true;
                    if(!instanceMember)break;
                    decltype(arguments) withReceiver;withReceiver.Add(binding.Name);for(const auto& supplied:arguments)withReceiver.Add(supplied);arguments=static_cast<decltype(arguments)&&>(withReceiver);
                    decltype(types) withType;FunctionLookup::Argument first;first.Type=type;first.IsLValue=true;first.IsReadOnly=!binding.Writable;withType.Add(first);for(const auto& supplied:types)withType.Add(supplied);types=static_cast<decltype(types)&&>(withType);name=qualified;break;
                }
                if(!binding.Writable)return Fail("Graph instance member access requires a mutable receiver: ",base);
                receiver=binding.Operand;Text qualified=type.Name;qualified.Append(".");qualified.Append(name.Substring(memberDot).CStr());name=qualified;break;
            }
        }
        FunctionLookup lookup(*_symbols,_sourceRoot); auto result=lookup.Resolve(name.CStr(),types);
        if (result.State!=FunctionLookup::Status::Found)
        {
            Text detail=name;detail.Append("\nArguments: ");
            for(size_t n=0;n<types.Count();++n)
            {
                if(n)detail.Append(", ");detail.Append(arguments[n]);detail.Append(" : ");detail.Append(types[n].Type.Name);detail.Append(types[n].Type.ArrayShape);
                detail.Append(types[n].IsLValue?(types[n].IsReadOnly?" [read-only storage]":" [writable storage]"):" [value]");
            }
            for(const auto& candidate:result.Named)
            {
                detail.Append("\nCandidate: ");detail.Append(candidate.QualifiedName);detail.Append("(");
                const auto* declaration=candidate.GetNode();bool comma=false;
                for(size_t p=0;p<declaration->Pins.Count();++p)
                {
                    const auto* pin=declaration->GetPin(p);if(pin->DeclaredType.Name.Equals(Text("exec")))continue;
                    if(comma)detail.Append(", ");comma=true;detail.Append(pin->Flow==VariableDeclaration::Direction::Out?"out ":"in ");
                    if(pin->IsConst)detail.Append("const ");detail.Append(pin->DeclaredType.Name);detail.Append(pin->DeclaredType.ArrayShape);
                    if(pin->IsReference)detail.Append("&");detail.Append(" ");detail.Append(pin->Name);
                }
                detail.Append(")");
            }
            return Fail("No unique typed high-level overload: ",detail);
        }
        const auto* node=result.Match.GetNode();
        for(const auto& section:node->Attributes)for(const auto& attribute:section.Attributes)if(attribute.Name.Equals(Text("NativeCallback")))
        {
            Text expected;for(const auto& token:attribute.Arguments)if(token.kind==Tokenizer::Token::String&&token.text.Length()>=2)expected=token.text.Substring(1,token.text.Length()-2);
            if(arguments.Count()!=1)return Fail("Native delegate binding requires one event target.");
            const AssemblyProgram::Callback* callback=nullptr;for(const auto& item:_program.Callbacks)if(item.Symbol.Equals(arguments[0]))callback=&item;
            if(!callback||!callback->Declaration)return Fail("Native delegate binding requires a named node/event target, not a raw address.");
            Text actual;for(size_t n=0;n<callback->Declaration->Pins.Count();++n){const auto* pin=callback->Declaration->GetPin(n);if(pin->Flow==VariableDeclaration::Direction::Out || pin->IsReference)return Fail("Native callback signature mismatch: ",callback->Name);if(n)actual.Append(",");actual.Append(FunctionLookup(*_symbols,_sourceRoot).ResolveType(pin->DeclaredType).Name);}
            if(!actual.Equals(expected))return Fail("Native callback signature mismatch; expected ",expected);
        }
        Text contractError;
        if (!ExternalSignature::Validate(*node,contractError)) return Fail("",contractError);
        if (node->GetExecutionKind()==NodeDeclaration::ExecutionKind::Explicit) return Fail("Bind explicit exec/callback connections for call: ",name);
        if (wantValue && node->GetExecutionKind()!=NodeDeclaration::ExecutionKind::Pure) return Fail("Capture impure calls explicitly before reading their outputs: ",name);
        Source::Anchor generatedOwner;
        if(result.Arrays.Count())
        {
            Text error;generatedOwner=FunctionLookup::SpecializeArrays(*node,result.Arrays,error);
            if(!generatedOwner)return Fail("Cannot specialize array call: ",error);
            node=static_cast<NodeDeclaration*>(generatedOwner.Get());
            _program.DeclarationOwners.Add(generatedOwner);
        }
        bool generic=false; for (size_t p=0;p<node->Pins.Count();++p) if (node->GetPin(p)->DeclaredType.IsWildcard()) generic=true;
        if (generic && !node->IsClosedTemplateInstance)
        {
            const auto specialized=WildcardSpecializer::Generate(*node,result.Wildcards);
            if (!specialized.Success) return Fail("Cannot specialize node: ",specialized.Error);
            if (specialized.NeedsRuntimeDispatch) return Fail("Runtime Wildcard dispatch is not defined by the current VoidAssembly rules: ",name);
            generatedOwner=specialized.Declaration;
            node=static_cast<NodeDeclaration*>(generatedOwner.Get());
            _program.DeclarationOwners.Add(generatedOwner);
        }
        NodeInstance instance; instance.Bind(const_cast<NodeDeclaration*>(node)); instance.OriginalDeclaration=(generic || result.Arrays.Count()) ? result.Match.GetNode() : nullptr; instance.CallName=result.Match.QualifiedName;instance.Receiver=receiver;
        instance.ErasedWildcardCall=node->IsClosedTemplateInstance || WildcardSpecializer::CanRunErased(*node);
        instance.Name=requestedName.Length() ? requestedName : NumberName("__vs_source",_sourceInstance++);
        size_t input=0,outputs=0; const VariableDeclaration* selected=nullptr;
        for (auto& pin:instance.Pins)
        {
            const auto* declaration=pin.GetDeclaration();
            if (declaration->Flow==VariableDeclaration::Direction::In)
            { if (input<arguments.Count()) pin.Expression=arguments[input++]; }
            else { ++outputs; if (member.Length() ? declaration->Name.Equals(member) : true) selected=declaration; }
        }
        if (wantValue && ((!member.Length() && outputs!=1) || !selected)) return Fail("Select exactly one declared output from call: ",name);
        const size_t index=_root.Instances.Count()+_sourceInstance++;
        if (!Inline(instance,index)) return false;
        if(outputs==1 && selected && requestedName.Length())
        {
            Text full=instance.Name;full.Append(".");full.Append(selected->Name.CStr());
            for(size_t b=0;b<_bindings.Count();++b)if(_bindings[b].Name.Equals(full))
            {
                const bool storage=node->Name.Equals(Text("Make")) && !selected->IsConst;
                if(storage)_bindings[b].Writable=true;
                const auto binding=_bindings[b];if(!AddBinding(instance.Name,binding.Operand,binding.Type,storage))return false;break;
            }
        }
        if (wantValue) { value=instance.Name; value.Append("."); value.Append(selected->Name.CStr()); if(memberPath.Length()){value.Append(memberPath);Text resolved;FunctionLookup::Argument resolvedType;if(!SourceValue(value,resolved,resolvedType))return false;value=resolved;} }
        return true;
    }
    #include "FlowLowering.inc"
public:
    explicit Builder(const NodeDeclaration& node, const IContainer* owner = nullptr,const Specialization* specialization=nullptr,const Builder* parent=nullptr,const Source* symbols=nullptr,const NodeDeclaration* sourceRoot=nullptr) : _root(node), _sourceRoot(sourceRoot ? sourceRoot : &node), _symbols(symbols), _owner(owner),_specialization(specialization),_parent(parent) { _program.Name = node.Name; _cursorPosition={&node,1,1}; }
    bool Build(AssemblyProgram& output, Text& error)
    {
        if (_root.HasErrors()) Fail("Cannot lower a declaration with parse errors.");
        else if ((_root.Type == NodeDeclaration::Assembly || _root.Type == NodeDeclaration::Macro) && !_root.HasValidExecutionPins()) Fail("Invalid explicit execution signature.");
        else if (_root.Type == NodeDeclaration::Event) Fail("External event signatures have no body to lower.");
        else if (_root.IsAutomaticAccessor) Fail("Bind automatic property backing storage before lowering.");
        else if (!SetupSlots()) { }
        else if (_root.Type == NodeDeclaration::Assembly)
        {
            AssemblyProgram assembly;
            if (ReadAsm(_root, Text(), assembly))
            {
                _program.Code = static_cast<decltype(assembly.Code)&&>(assembly.Code);
                _program.Origins = static_cast<decltype(assembly.Origins)&&>(assembly.Origins);
                for (auto& op : _program.Code)
                    if (op.Kind != I::Label)
                        for (size_t p=0;p<op.Paramiters.Count();++p)
                        {
                            // Callable and exec-label identities are not data operands.
                            if ((op.Kind==I::Call && p==0) || ((op.Kind==I::Jump && p+1==op.Paramiters.Count()) || op.Kind==I::Link)) continue;
                            auto& param=op.Paramiters[p];
                            for (const auto& binding : _bindings)
                                if (param.ParamiterText.Equals(binding.Name)) { param.ParamiterText = binding.Operand; break; }
                        }
                if (_root.GetExecutionKind() == NodeDeclaration::ExecutionKind::Explicit)
                {
                    for (size_t i = 0; i < _root.Pins.Count(); ++i)
                    {
                        const auto* pin = _root.GetPin(i);
                        if (!pin || !pin->DeclaredType.Name.Equals(Text("exec"))) continue;
                        if (pin->Flow == VariableDeclaration::Direction::In)
                        {
                            if (pin->DeclaredType.IsArray()) { Fail("Specialize exec input arrays before lowering."); break; }
                            _program.Entries.Add(pin->Name);
                        }
                        else _program.ExecOutputs.Add(pin->Name);
                    }
                }
                else
                {
                    Text entry("__vs_entry");
                    for (;;)
                    {
                        bool collision = false;
                        for (const auto& op : _program.Code) if (op.Kind == I::Label && op.Paramiters[0].ParamiterText.Equals(entry)) collision = true;
                        if (!collision) break;
                        entry.Append("_");
                    }
                    AssemblyProgram initial; initial.Name = _program.Name;
                    // Prepend through fresh arrays, preserving instruction origins.
                    I label; Text text = entry; text.Append(":"); label.TryParshe(text);
                    initial.Code.Add(label); AssemblyProgram::Origin origin; origin.Node = _root.Name; initial.Origins.Add(origin);
                    for (size_t i = 0; i < _program.Code.Count(); ++i) { initial.Code.Add(_program.Code[i]); initial.Origins.Add(_program.Origins[i]); }
                    _program.Code = static_cast<decltype(initial.Code)&&>(initial.Code);
                    _program.Origins = static_cast<decltype(initial.Origins)&&>(initial.Origins); _program.Entries.Add(entry);
                }
            }
        }
        else if (_root.HasUnboundBody) { BuildSourceFlow(); }
        else if (_root.GetExecutionKind() == NodeDeclaration::ExecutionKind::Explicit) Fail("Bind the root's explicit exec graph before lowering.");
        else
        {
            AssemblyProgram::Origin origin; origin.Node = _root.Name;
            const Text entry("__vs_entry"); _program.Entries.Add(entry); EmitLabel(entry, origin);
            const auto initialize = [&](const VariableDeclaration& local) -> bool
            {
                if (!local.HasDefault || !local.Default) return true;
                const auto type=_symbols?FunctionLookup(*_symbols,_sourceRoot).ResolveType(local.DeclaredType):local.DeclaredType;
                if((local.Default->IsArray||local.Default->IsGroup)&&(type.IsArray()||type.Format||type.Type==TypeInfo::Kind::Struct))return true; // Initialized by the typed composite slot, as in FlowLocals.
                Text value; if (!Operand(Tokens(local.Default->Tokens), local, value)) return false;
                for (const auto& binding : _bindings) if (binding.Name.Equals(local.Name)) CopyValue(value, binding.Operand, origin);
                return !_error.Length();
            };
            for (size_t i = 0; i < _root.Fields.Count() && !_error.Length(); ++i)
                if (const auto* local = _root.GetField(i)) if (local->Type == VariableDeclaration::Kind::Local) initialize(*local);
            for (const auto& local : _root.Locals) if (!_error.Length()) initialize(local);
            VEUtils::Array<unsigned char> states;
            for (size_t i=0;i<_root.Instances.Count();++i) states.Add(0);
            const auto pure=[&](size_t index) -> bool
            {
                const auto& instance=_root.Instances[index];
                if (!instance || !instance->Node || instance->Node->GetExecutionKind()!=NodeDeclaration::ExecutionKind::Pure) return false;
                for (const auto& pin:instance->Pins)
                { const auto* declaration=pin.GetDeclaration(); if (declaration && declaration->Flow==VariableDeclaration::Direction::In && declaration->IsReference && !declaration->IsConst) return false; }
                return true;
            };
            const auto emit=[&](auto&& self,size_t index,size_t limit) -> bool
            {
                if (states[index]==2) return true;
                const auto& instance=_root.Instances[index];
                if (!instance) { states[index]=2; return true; }
                if (!instance->Node) return Fail("Unbound node instance.");
                if (states[index]==1) return Fail("Cyclic pure data dependency: ",instance->Name);
                states[index]=1;
                for (const auto& pin:instance->Pins)
                {
                    const auto* declaration=pin.GetDeclaration(); if (!declaration || declaration->Flow!=VariableDeclaration::Direction::In) continue;
                    Text expression;
                    for (const auto& token:Tokenizer::Tokenize(pin.Expression)) if (!token.IsTrivia() && token.kind!=Tokenizer::Token::EndOfFile) expression.Append(token.text.CStr());
                    for (size_t dependency=0;dependency<_root.Instances.Count();++dependency)
                    {
                        const auto& source=_root.Instances[dependency]; if (!source || !source->Name.Length()) continue;
                        const auto& name=source->Name;
                        if (expression.Length()<=name.Length() || expression[name.Length()]!='.' || memcmp(expression.CStr(),name.CStr(),name.Length())) continue;
                        if (states[dependency]==2) break;
                        if (!pure(dependency) || dependency>=limit) return Fail("Data dependency crosses an exec/effect boundary: ",name);
                        if (!self(self,dependency,limit)) return false;
                        break;
                    }
                }
                if (!Inline(*instance,index)) return false;
                states[index]=2; return true;
            };
            for (size_t i=0;i<_root.Instances.Count() && !_error.Length();++i)
            {
                size_t limit=i+1;
                while (limit<_root.Instances.Count() && pure(limit)) ++limit;
                if (!emit(emit,i,limit)) break;
            }
            if (!_error.Length()) Emit("ret;", origin);
        }
        for (size_t i = 0; i < _bodies.Code.Count(); ++i)
        { _program.Code.Add(_bodies.Code[i]); _program.Origins.Add(_bodies.Origins[i]); }
        if (_root.NeedsImplicitExecutionPins() && !_program.ExecOutputs.Count()) _program.ExecOutputs.Add(Text("then"));
        if (_error.Length()) { error = _error; return false; }
        output = static_cast<AssemblyProgram&&>(_program); return true;
    }
};

thread_local NodeLowerer::Builder::BodyCache* NodeLowerer::Builder::ActiveCache=nullptr;

NodeLowerer::Result NodeLowerer::Lower(const NodeDeclaration& declaration, bool optimize)
{
    return LowerOwned(declaration,nullptr,optimize);
}
NodeLowerer::Result NodeLowerer::Lower(const NodeDeclaration& declaration,const IContainer& owner,bool optimize)
{
    return LowerOwned(declaration,&owner,optimize);
}
NodeLowerer::Result NodeLowerer::Lower(const NodeDeclaration& declaration,const Specialization& specialization,bool optimize)
{ return LowerOwned(declaration,nullptr,optimize,&specialization); }
NodeLowerer::Result NodeLowerer::Lower(const NodeDeclaration& declaration,const IContainer& owner,const Specialization& specialization,bool optimize)
{ return LowerOwned(declaration,&owner,optimize,&specialization); }
NodeLowerer::Result NodeLowerer::LowerInstance(const NodeInstance& instance,bool optimize)
{
    if (!instance.Node) { Result result; result.Error=Text("Cannot specialize an unbound node instance."); return result; }
    Specialization specialization;
    for (const auto& pin:instance.Pins) if (pin.HasArrayCount)
    {
        const auto* declaration=pin.GetDeclaration();
        if (!declaration) { Result result; result.Error=Text("Array instance pin has no declaration."); return result; }
        ArrayCount count; count.Pin=declaration->Name; count.Count=pin.ArrayCount; specialization.ArrayCounts.Add(count);
    }
    bool generic=false; for (size_t p=0;p<instance.Node->Pins.Count();++p) if (instance.Node->GetPin(p)->DeclaredType.IsWildcard()) generic=true;
    if (generic)
    {
        WildcardSpecializer::Bindings types;
        for (const auto& pin:instance.Pins) if (pin.GetDeclaration() && pin.GetDeclaration()->DeclaredType.IsWildcard()) types.Add(pin.Wildcard);
        const auto specialized=WildcardSpecializer::Generate(*instance.Node,types);
        if (!specialized.Success || specialized.NeedsRuntimeDispatch)
        { Result result; result.Error=specialized.NeedsRuntimeDispatch ? Text("Runtime Wildcard dispatch is not defined by the current VoidAssembly rules.") : specialized.Error; return result; }
        auto result=Lower(*static_cast<NodeDeclaration*>(specialized.Declaration.Get()),specialization,optimize);
        if (result.Success)
        {
            result.Raw.DeclarationOwners.Add(specialized.Declaration); result.Optimized.DeclarationOwners.Add(specialized.Declaration);
            result.Raw.SpecializationKey=result.Optimized.SpecializationKey=specialized.Key;
        }
        return result;
    }
    return Lower(*instance.Node,specialization,optimize);
}
NodeLowerer::Result NodeLowerer::Lower(const Source& source,const NodeDeclaration& declaration,bool optimize)
{ return LowerOwned(declaration,FindOwner(source,declaration),optimize,nullptr,&source); }
NodeLowerer::Result NodeLowerer::Lower(const Source& source,const NodeDeclaration& declaration,const Specialization& specialization,bool optimize)
{ return LowerOwned(declaration,FindOwner(source,declaration),optimize,&specialization,&source); }
NodeLowerer::Result NodeLowerer::LowerOwned(const NodeDeclaration& declaration,const IContainer* owner,bool optimize,const Specialization* specialization,const Source* source,bool retainRaw,bool deferValidation,const NodeDeclaration* sourceRoot)
{
    #ifdef VOIDSCRIPT_COMPILE_PROFILE
    clock_t profileLast=clock();
    #endif
    Result result; Builder builder(declaration,owner,specialization,nullptr,source,sourceRoot);
    result.Position={&declaration,1,1};
    if (!builder.Build(result.Raw, result.Error)) { result.Position=builder._failurePosition.Declaration ? builder._failurePosition : builder._cursorPosition; return result; }
    for(const auto& field:result.Raw.Fields)if(field.IsGlobal && field.Declaration && field.Owner.Equals(result.Raw.Owner))
    {
        const auto& root=field.Declaration->Name;bool shadowed=false;
        for(const auto& parameter:result.Raw.Parameters)if(parameter.Name.Equals(root))shadowed=true;
        for(const auto& local:result.Raw.Slots)if(local.Name.Equals(root)||local.SourceName.Equals(root))shadowed=true;
        if(shadowed)continue;
        for(auto& instruction:result.Raw.Code)if(instruction.Kind!=I::Label && instruction.Kind!=I::Link)
            for(size_t n=0;n<instruction.Paramiters.Count();++n)
            {
                if((instruction.Kind==I::Call && n==0)||(instruction.Kind==I::Jump && n+1==instruction.Paramiters.Count()))continue;
                auto& text=instruction.Paramiters[n].ParamiterText;
                if(text.Length()>root.Length() && (text[root.Length()]=='.'||text[root.Length()]=='[') && text.Substring(0,root.Length()).Equals(root))
                {Text mapped=field.Name;mapped.Append(text.Substring(root.Length()));text=static_cast<Text&&>(mapped);}
            }
    }
    VS_PHASE("build");
    AssemblyValidator::Context context; context.Symbols=source; context.Owner=owner; context.Scope=sourceRoot?sourceRoot:&declaration;
    const auto resolved=AssemblyValidator::ResolveAndValidate(result.Raw,context);
    if (!resolved.Success) { result.Error=resolved.Failure.Message; result.Position=ValidationPosition(declaration,result.Raw,resolved.Failure); return result; }
    VS_PHASE("resolve");
    // Qualified references from another container bind to the same global
    // declaration and symbol as accesses inside the declaring library.
    if (source)
    {
        VEUtils::Array<AssemblyProgram::Field> globals;
        const auto collect=[&](auto&& self,const Source::Anchor& anchor,const Text& prefix) -> void
        {
            const auto* container=dynamic_cast<const IContainer*>(anchor.Get()); if (!container) return;
            Text ownerName=DeclarationNames::Qualify(*container,prefix);
            if (container->GetKind()==IContainer::ContainerKind::Library)
                for (size_t f=0;f<container->Fields.Count();++f)
                { const auto* field=container->GetField(f); AssemblyProgram::Field global; global.Name=AssemblyProgram::GlobalName(ownerName,field->Name); global.Owner=ownerName; global.IsGlobal=true; global.Type=FunctionLookup(*source,container).ResolveType(field->DeclaredType); global.IsReadOnly=field->IsConst; global.Declaration=field; globals.Add(global); }
            for (const auto& child:container->Declarations) self(self,child,ownerName);
        };
        for (const auto& anchor:source->Anchors) collect(collect,anchor,Text());
        for (size_t i=0;i<globals.Count();++i) for (size_t j=0;j<i;++j)
            if (globals[i].Name.Equals(globals[j].Name) && globals[i].Declaration!=globals[j].Declaration)
            { result.Error=Text("Library global symbol collision: "); result.Error.Append(globals[i].Name.CStr()); return result; }
        for (auto& op:result.Raw.Code) for (auto& parameter:op.Paramiters)
            if (parameter.Operand==I::OperandKind::Variable && parameter.StorageDeclaration)
                for (const auto& global:globals) if (global.Declaration==parameter.StorageDeclaration)
                {
                    for (const auto& local:result.Raw.Slots) if (local.Name.Equals(global.Name) || local.SourceName.Equals(global.Name))
                    { result.Error=Text("Library global symbol collides with local/parameter: "); result.Error.Append(global.Name.CStr()); return result; }
                    for (const auto& local:result.Raw.Parameters) if (local.Name.Equals(global.Name))
                    { result.Error=Text("Library global symbol collides with parameter: "); result.Error.Append(global.Name.CStr()); return result; }
                    parameter.ParamiterText=global.Name;
                    bool found=false; for (const auto& existing:result.Raw.Fields) if (existing.Declaration==global.Declaration) found=true;
                    if (!found) { auto typed=global; typed.Type=parameter.DefincionType; result.Raw.Fields.Add(typed); }
                    break;
                }
    }
    VS_PHASE("globals");
    if (!AssemblyOptimizer::ExpandLinks(result.Raw,result.Error)) return result;
    VS_PHASE("links");

    result.Optimized = result.Raw;
    if(optimize)
    {if (!AssemblyOptimizer::Optimize(result.Optimized, result.Optimization, result.Error,&context)) return result;}
    else
    {
        result.Optimization = AssemblyOptimizer::Stats();
        result.Optimization.Before = result.Optimization.After = result.Raw.Code.Count();
    }
    VS_PHASE("optimize");
    if(retainRaw && optimize && !AssignRegisters(result.Raw,result.Error))return result;
    if (!AssignRegisters(result.Optimized,result.Error,optimize)) return result;
    VS_PHASE("registers");
    if (optimize)
    {
        size_t removed=0,propagated=0;
        if (!AssemblyOptimizer::OptimizeMoves(result.Optimized,removed,propagated,result.Error,&context)) return result;
        result.Optimization.MovesRemoved+=removed; result.Optimization.ConstantsPropagated+=propagated;
        result.Optimization.After=result.Optimized.Code.Count();
    }
    VS_PHASE("moves");
    if(retainRaw && optimize)
    {
        const auto rawValid=AssemblyValidator::ResolveAndValidate(result.Raw,context);
        if (!rawValid.Success) { result.Error=rawValid.Failure.Message; result.Position=ValidationPosition(declaration,result.Raw,rawValid.Failure); return result; }
        BindOperands(result.Raw);
    }
    const auto finalValid=deferValidation ? AssemblyValidator::Resolve(result.Optimized,context) : AssemblyValidator::ResolveAndValidate(result.Optimized,context);
    if (!finalValid.Success) { result.Error=finalValid.Failure.Message; result.Position=ValidationPosition(declaration,result.Optimized,finalValid.Failure); return result; }
    VS_PHASE("validate");
    BindOperands(result.Optimized);
    if(retainRaw && !optimize)result.Raw=result.Optimized;
    if(!retainRaw)result.Raw=AssemblyProgram();
    VS_PHASE("bind");
    result.Success = true; return result;
}

bool NodeLowerer::AssignRegisters(AssemblyProgram& input,Text& error,bool eliminateDeadStores)
{
    error.Clear(); AssemblyProgram program=input;
    if (!AssemblyOptimizer::ExpandLinks(program,error)) return false;
    if (program.Code.Count()!=program.Origins.Count())
    { error=Text("Instruction/source-map counts differ."); return false; }
    AssemblyNameIndex slotNames(program.Slots.Count());
    for(size_t n=0;n<program.Slots.Count();++n)slotNames.Add(program.Slots[n].Name,n);
    VEUtils::Array<unsigned char> usedSlots;usedSlots.Resize(program.Slots.Count());
    for(const auto& op:program.Code)for(const auto& parameter:op.Paramiters)
    {
        const auto& text=parameter.ParamiterText;const size_t slot=slotNames.Find(text);
        if(slot!=SIZE_MAX)usedSlots[slot]=1;
        for(size_t n=0;n<text.Length();++n)if(text[n]=='.'||text[n]=='[')
        {
            const size_t root=slotNames.Find(text.Substring(0,n));if(root!=SIZE_MAX){usedSlots[root]=1;program.Slots[root].IsAddressTaken=true;}
            if(text[n]=='[')
            {
                size_t end=n+1;while(end<text.Length() && text[end]!=']')++end;
                if(end<text.Length()){const size_t index=slotNames.Find(text.Substring(n+1,end-n-1));if(index!=SIZE_MAX){usedSlots[index]=1;program.Slots[index].IsAddressTaken=true;}}
            }
        }
        if(text.Length()>5 && text.Substring(text.Length()-5).Equals(Text(".Data")))
        {const size_t addressed=slotNames.Find(text.Substring(0,text.Length()-5));if(addressed!=SIZE_MAX)program.Slots[addressed].IsAddressTaken=true;}
    }
    VEUtils::Array<size_t> variables;
    bool reserved[100]={};
    for(const auto& instruction:program.Code)for(const auto& parameter:instruction.Paramiters)
    {
        const auto& text=parameter.ParamiterText;
        for(size_t n=0;n<text.Length();++n)if(text[n]=='[')
        {
            size_t end=n+1;while(end<text.Length() && text[end]!=']')++end;
            MemoryRange::Bound index;if(end<text.Length() && MemoryRange::ReadBound(text.Substring(n+1,end-n-1),index) && index.IsRegister)reserved[index.Register]=true;
        }
        MemoryRange range;if(MemoryRange::Parse(parameter.ParamiterText,range))
        {if(range.Start.IsRegister)reserved[range.Start.Register]=true;if(range.End.IsRegister)reserved[range.End.Register]=true;}
    }
    for (const auto& instruction:program.Code) if (instruction.Kind!=I::Label)
        for (const auto& parameter:instruction.Paramiters) if (RegisterName(parameter.ParamiterText))
        {
            size_t number=0;
            for (size_t n=1;n<parameter.ParamiterText.Length();++n)
            { if (number>99) break; number=number*10+static_cast<size_t>(parameter.ParamiterText[n]-'0'); }
            if (number>=100) { error=Text("Register bank contains only r0 through r99."); return false; }
            reserved[number]=true;
        }
    for (size_t s=0;s<program.Slots.Count();++s)
    {
        const auto& slot=program.Slots[s]; if (slot.IsInput || slot.IsOutput || slot.IsAddressTaken) continue;
        if (RegisterName(slot.Name)) { error=Text("Temporary storage name collides with a register: "); error.Append(slot.Name.CStr()); return false; }
        if (!usedSlots[s]) continue;
        if (slot.Type.Type==TypeInfo::Kind::Graph || slot.Type.Type==TypeInfo::Kind::Interface) continue; // Runtime handles carry type/ownership state, not one register word.
        if (slot.Type.NativeSize && (slot.Type.NativeSymbol || slot.Type.Type==TypeInfo::Kind::Struct) && !slot.Type.IsArray()) continue; // Real native memory never occupies a scalar register.
        if (slot.Type.IsArray() || (!slot.Type.IsCoreValue() && !slot.Type.Name.Equals(Text("bool")) && slot.Type.Type!=TypeInfo::Kind::Graph && slot.Type.Type!=TypeInfo::Kind::Interface && slot.Type.Type!=TypeInfo::Kind::Enum && slot.Type.Type!=TypeInfo::Kind::MemoryAddress))
        { error=Text("Aggregate/unresolved temporary needs explicit memory lowering: "); error.Append(slot.SourceName.CStr()); return false; }
        variables.Add(s);
    }
    const size_t count=variables.Count(), length=program.Code.Count();
    if (!count) { input=static_cast<AssemblyProgram&&>(program); return true; }
    if (length>SIZE_MAX/count || count>SIZE_MAX/count) { error=Text("Register analysis size overflow."); return false; }
    const size_t words=(count+63)/64;
    if(length>SIZE_MAX/words){error=Text("Register bitset size overflow.");return false;}
    VEUtils::Array<uint64_t> uses,defs,liveIn,liveOut;
    VEUtils::Array<unsigned char> edges;
    uses.Resize(length*words);defs.Resize(length*words);liveIn.Resize(length*words);liveOut.Resize(length*words);edges.Resize(count*count);
    const auto test=[&](const VEUtils::Array<uint64_t>& bits,size_t row,size_t column){return (bits[row*words+column/64]&(UINT64_C(1)<<(column%64)))!=0;};
    const auto set=[&](VEUtils::Array<uint64_t>& bits,size_t row,size_t column){bits[row*words+column/64]|=UINT64_C(1)<<(column%64);};
    AssemblyNameIndex variableNames(count);
    for(size_t v=0;v<count;++v)variableNames.Add(program.Slots[variables[v]].Name,v);
    const AssemblyLabelIndex labels(program);
    const auto variable=[&](const Text& name) -> size_t {return variableNames.Find(name);};
    const auto label=[&](const Text& name) -> size_t {return labels.Find(name);};
    VEUtils::Array<size_t> first,second;
    first.Resize(length); second.Resize(length);
    for (size_t i=0;i<length;++i)
    {
        const auto& op=program.Code[i]; first[i]=second[i]=SIZE_MAX;
        if (op.Kind==I::Jump)
        { first[i]=label(op.Paramiters[op.Paramiters.Count()-1].ParamiterText); if (op.Paramiters.Count()==2) second[i]=i+1; }
        else if (op.Kind!=I::Return && op.Kind!=I::Trap) first[i]=i+1;
        if (op.Kind==I::Label) continue;
        if (op.Kind==I::Link) first[i]=i+1; // Unexpanded caller-supplied body returns through its host hook.
        for (size_t p=0;p<op.Paramiters.Count();++p)
        {
            if ((op.Kind==I::Call && p==0) || ((op.Kind==I::Jump && p+1==op.Paramiters.Count()) || op.Kind==I::Link)) continue;
            const size_t v=variable(op.Paramiters[p].ParamiterText); if (v==SIZE_MAX) continue;
            bool output=(op.Kind==I::Store && p==1) || (op.Kind==I::Move && p==0) || (op.Kind==I::Load && p==0);
            if(op.Kind==I::Call)
            {
                // Validation has resolved call direction. An out argument is a
                // definition, not an uninitialized value live from function entry.
                output=op.Paramiters[p].DefincionFlow==I::Paramiter::Output;
                if(output)set(defs,i,v);else set(uses,i,v);
                const NodeDeclaration* declaration=op.Paramiters[0].CallableDeclaration;
                size_t skip=0;
                for(const auto& callee:program.Callees)if(callee.Symbol.Equals(op.Paramiters[0].ParamiterText))
                {declaration=callee.Declaration;skip=callee.HasReceiver ? 1 : 0;break;}
                size_t argument=1+skip;
                if(declaration)for(size_t pin=0;pin<declaration->Pins.Count();++pin)
                {
                    const auto* formal=declaration->GetPin(pin);if(formal->DeclaredType.Name.Equals(Text("exec")))continue;
                    if(argument++==p && formal->IsReference && !formal->IsConst)set(defs,i,v);
                }
            }
            else if (output) set(defs,i,v); else set(uses,i,v);
        }
    }
    // Only compiler-owned, nonescaping scalar slots can lose dead stores. Raw
    // registers, parameters, fields and storage exposed to a call stay observable.
    VEUtils::Array<unsigned char> removedStores,exposed;
    removedStores.Resize(length); exposed.Resize(count);
    for (const auto& op:program.Code) if (op.Kind==I::Call)
        for (size_t p=1;p<op.Paramiters.Count();++p)
        { const size_t v=variable(op.Paramiters[p].ParamiterText); if (v!=SIZE_MAX) exposed[v]=1; }
    for (;;)
    {
        for (size_t n=0;n<length*words;++n) liveIn[n]=liveOut[n]=0;
        bool changed=true;
        while (changed)
        {
            changed=false;
            for (size_t n=length;n>0;--n)
            {
                const size_t i=n-1;
                for(size_t w=0;w<words;++w)
                {
                    uint64_t out=0;
                    if(first[i]<length)out|=liveIn[first[i]*words+w];
                    if(second[i]<length)out|=liveIn[second[i]*words+w];
                    const uint64_t in=uses[i*words+w]|(out&~defs[i*words+w]);
                    if(liveOut[i*words+w]!=out || liveIn[i*words+w]!=in){changed=true;liveOut[i*words+w]=out;liveIn[i*words+w]=in;}
                }
            }
        }
        bool erased=false;
        if (eliminateDeadStores) for (size_t i=0;i<length;++i)
        {
            const auto& op=program.Code[i];
            if (removedStores[i] || op.Kind!=I::Store) continue;
            const size_t v=variable(op.Paramiters[1].ParamiterText);
            if (v==SIZE_MAX || exposed[v] || test(liveOut,i,v)) continue;
            removedStores[i]=1; erased=true;
            for (size_t w=0;w<words;++w) uses[i*words+w]=defs[i*words+w]=0;
        }
        if (!erased) break;
        }
    VEUtils::Array<size_t> live,defined,out;
    const auto indices=[&](const VEUtils::Array<uint64_t>& bits,size_t row,VEUtils::Array<size_t>& target)
    {target.Clear();for(size_t w=0;w<words;++w){uint64_t value=bits[row*words+w];size_t bit=0;while(value){if(value&1)target.Add(w*64+bit);value>>=1;++bit;}}};
    for(size_t i=0;i<length;++i)
    {
        indices(liveIn,i,live);indices(defs,i,defined);indices(liveOut,i,out);
        for(size_t a=0;a<live.Count();++a)for(size_t b=0;b<a;++b)edges[live[a]*count+live[b]]=edges[live[b]*count+live[a]]=1;
        for(auto a:defined)for(auto b:out)if(a!=b)edges[a*count+b]=edges[b*count+a]=1;
        if(program.Code[i].Kind==I::Call)
        {
            // Distinct argument storage must not become aliases inside native
            // code, even when an input dies as an output becomes live.
            VEUtils::Array<size_t> arguments;
            for(size_t p=1;p<program.Code[i].Paramiters.Count();++p)
            {const size_t v=variable(program.Code[i].Paramiters[p].ParamiterText);if(v!=SIZE_MAX)arguments.Add(v);}
            for(size_t a=0;a<arguments.Count();++a)for(size_t b=0;b<a;++b)if(arguments[a]!=arguments[b])edges[arguments[a]*count+arguments[b]]=edges[arguments[b]*count+arguments[a]]=1;
        }
    }
    VEUtils::Array<size_t> degrees;degrees.Resize(count);
    for(size_t a=0;a<count;++a)for(size_t b=0;b<count;++b)degrees[a]+=edges[a*count+b];
    VEUtils::Array<size_t> order,colors;
    for (size_t a=0;a<count;++a) { order.Add(a); colors.Add(SIZE_MAX); }
    for (size_t i=0;i<count;++i)
    {
        size_t best=i;
        for (size_t n=i+1;n<count;++n) if (degrees[order[n]]>degrees[order[best]]) best=n;
        const size_t temporary=order[i]; order[i]=order[best]; order[best]=temporary;
        const size_t a=order[i]; bool unavailable[100]; memcpy(unavailable,reserved,sizeof(reserved));
        for (size_t b=0;b<count;++b) if (edges[a*count+b] && colors[b]<100) unavailable[colors[b]]=true;
        size_t reg=0; while (reg<100 && unavailable[reg]) ++reg;
        if (reg==100) { error=Text("Register pressure exceeds r0..r99; explicit memory storage is required."); return false; }
        colors[a]=reg;
    }
    for (size_t v=0;v<count;++v) { AssemblyProgram::RegisterValue value; value.Slot=variables[v]; value.Register=colors[v]; program.RegisterValues.Add(value); }
    for (auto& op:program.Code) if (op.Kind!=I::Label)
    {
        const bool localLoad=op.Kind==I::Load && variable(op.Paramiters[1].ParamiterText)!=SIZE_MAX;
        const bool localStore=op.Kind==I::Store && variable(op.Paramiters[1].ParamiterText)!=SIZE_MAX;
        for (size_t p=0;p<op.Paramiters.Count();++p)
        {
            if ((op.Kind==I::Call && p==0) || ((op.Kind==I::Jump && p+1==op.Paramiters.Count()) || op.Kind==I::Link)) continue;
            auto& operand=op.Paramiters[p]; const size_t v=variable(operand.ParamiterText); if (v==SIZE_MAX) continue;
            operand.ParamiterText=NumberName("r",colors[v]); operand.DefincionType=program.Slots[variables[v]].Type;
            operand.StorageDeclaration=program.Slots[variables[v]].Declaration;
        }
        if (localLoad) op.Kind=I::Move;
        if (localStore) { op.Kind=I::Move; const auto source=op.Paramiters[0]; op.Paramiters[0]=op.Paramiters[1]; op.Paramiters[1]=source; }
    }
    AssemblyProgram compact=program; compact.Code.Clear(); compact.Origins.Clear();
    for (size_t i=0;i<length;++i) if (!removedStores[i])
    { compact.Code.Add(program.Code[i]); compact.Origins.Add(program.Origins[i]); }
    compact.Operands.Clear(); input=static_cast<AssemblyProgram&&>(compact); return true;
}

void NodeLowerer::BindOperands(AssemblyProgram& program)
{
    using K=AssemblyProgram::StorageKind;
    program.Operands.Clear();
    for (size_t i=0;i<program.Code.Count();++i)
        for (size_t p=0;p<program.Code[i].Paramiters.Count();++p)
        {
            const auto& instruction=program.Code[i]; const auto& text=instruction.Paramiters[p].ParamiterText;
            AssemblyProgram::Operand ref; ref.Instruction=i; ref.Argument=p;
            const auto& resolved=instruction.Paramiters[p];
            if (instruction.Kind==I::Label) ref.Kind=K::Label;
            else if (resolved.Operand==I::OperandKind::Value || resolved.Operand==I::OperandKind::ConstantArray)
            { ref.Kind=K::Literal; ref.Declaration=resolved.StorageDeclaration; }
            else if (resolved.Operand==I::OperandKind::Label) ref.Kind=K::Label;
            else if (resolved.Operand==I::OperandKind::Node || resolved.Operand==I::OperandKind::Event) ref.Kind=K::Callable;
            else if (instruction.Kind==I::Call && p==0) ref.Kind=K::Callable;
            else if ((instruction.Kind==I::Jump && p+1==instruction.Paramiters.Count()) || instruction.Kind==I::Link) ref.Kind=K::Label;
            else if (text.Equals(Text("this")) && program.ReceiverType.Length()) ref.Kind=K::Receiver;
            else if (RegisterName(text)) { ref.Kind=K::Register; ref.Declaration=instruction.Paramiters[p].StorageDeclaration; }
            else if (Immediate(text)) ref.Kind=K::Literal;
            else
            {
                for (size_t s=0;s<program.Slots.Count();++s) if (program.Slots[s].Name.Equals(text))
                {
                    ref.Index=s; ref.Kind=K::Local; ref.Declaration=program.Slots[s].Declaration;
                    for (size_t n=0;n<program.Parameters.Count();++n)
                        if (program.Parameters[n].Name.Equals(program.Slots[s].SourceName))
                        { ref.Kind=K::Parameter; ref.Index=n; ref.Declaration=program.Parameters[n].Declaration; break; }
                    break;
                }
                if (ref.Kind==K::Unresolved) for (size_t f=0;f<program.Fields.Count();++f)
                {
                    const auto& field=program.Fields[f];
                    Text name=field.IsGlobal ? field.Name : (program.ReceiverType.Length() ? Text("this.") : program.Owner);
                    if (!field.IsGlobal) { if (!program.ReceiverType.Length()) name.Append("."); name.Append(field.Name.CStr()); }
                    if (text.Equals(name))
                    { ref.Kind=field.IsGlobal || !program.ReceiverType.Length() ? K::LibraryField : K::InstanceField; ref.Index=f; ref.Declaration=program.Fields[f].Declaration; break; }
                }
            }
            program.Operands.Add(ref);
        }
}
namespace
{
Text CName(const Text& name)
{
    Text result;
    for (size_t i=0;i<name.Length();++i) { const char ch=VEUtils::IsLetterOrDigit(name[i]) || name[i]=='_' ? name[i] : '_'; result.Append(&ch,1); }
    return result;
}
Text TypeName(const TypeInfo& type)
{ Text result=type.Name; result.Append(type.ArrayShape.CStr()); return result; }
void AppendGlobalField(Text& output,const AssemblyProgram::Field& field)
{
    const auto* declaration=field.Declaration;
    if (declaration)
    {
        for (const auto& comment:declaration->DocumentationComments) { output.Append(comment.text.CStr()); output.Append("\n"); }
        for (const auto& attribute:declaration->Attributes) for (const auto& token:attribute.Tokens) output.Append(token.text.CStr());
    }
    if (field.IsReadOnly) output.Append("const ");
    output.Append(TypeName(field.Type).CStr()); if (declaration && declaration->IsReference) output.Append("&");
    output.Append(" "); output.Append(field.Name.CStr());
    if (declaration && declaration->HasDefault && declaration->Default) { output.Append(" = "); output.Append(Tokens(declaration->Default->Tokens).CStr()); }
    output.Append(";\n");
}

}
AssemblyProgram::Text AssemblyProgram::GenerateStructured(bool includeData) const
{
    Text result;
    if (includeData)
    {
        for (const auto& field:Fields) if (field.IsGlobal) AppendGlobalField(result,field);
        if (ReceiverType.Length())
        {
            result.Append("struct "); result.Append(CName(Owner).CStr()); result.Append("Data\n{\n");
            for (const auto& field:Fields) if (!field.IsGlobal)
            {
                result.Append("    "); if (field.IsReadOnly) result.Append("const ");
                result.Append(TypeName(field.Type).CStr()); result.Append(" "); result.Append(field.Name.CStr()); result.Append(";\n");
            }
            result.Append("};\n\n");
        }
        else if (Fields.Count()) result.Append("\n");
    }
    for (const auto& attribute:Attributes)
    { for (const auto& token:attribute.Tokens) result.Append(token.text.CStr()); result.Append("\n"); }
    if (IsExported) result.Append("[Export] ");
    if (IsExternal) result.Append("event "); else result.Append("asm ");
    if (Owner.Length()) { result.Append(CName(Owner).CStr()); result.Append("_"); }
    result.Append(CName(Name).CStr());
    if (SpecializationKey.Length()) { result.Append("__"); result.Append(CName(SpecializationKey).CStr()); }
    result.Append("(");
    bool comma=false;
    if (ReceiverType.Length()) { result.Append("in "); result.Append(CName(Owner).CStr()); result.Append("& this"); comma=true; }
    for (const auto& parameter:Parameters)
    {
        if (comma) result.Append(", "); comma=true;
        for (const auto& attribute:parameter.Attributes) for (const auto& token:attribute.Tokens) result.Append(token.text.CStr());
        result.Append(parameter.IsOutput ? "out " : "in "); if (parameter.IsReadOnly) result.Append("const ");
        result.Append(TypeName(parameter.Type).CStr()); if (parameter.IsReference) result.Append("&");
        result.Append(" "); result.Append(parameter.Name.CStr());
        if (parameter.HasDefault) { result.Append(" = "); result.Append(parameter.Default.CStr()); }
    }
    result.Append(")");
    if (Declaration && Declaration->IsPure) result.Append(" pure");
    if (IsAsync) result.Append(" async");
    if (Target.Length()) { result.Append(" "); result.Append(Target.CStr()); }
    if (IsExternal) { result.Append(";\n"); return result; }
    result.Append("\n{\n");
    size_t referenceIndex=0;
    for (size_t index=0;index<Code.Count();++index)
    {
        auto display=Code[index];
        while (referenceIndex<Operands.Count() && Operands[referenceIndex].Instruction<index) ++referenceIndex;
        while (referenceIndex<Operands.Count() && Operands[referenceIndex].Instruction==index)
        {
            const auto& reference=Operands[referenceIndex++];
            if (reference.Kind==StorageKind::Parameter && reference.Index<Parameters.Count())
                display.Paramiters[reference.Argument].ParamiterText=Parameters[reference.Index].Name;
            else if (reference.Kind==StorageKind::LibraryField && reference.Index<Fields.Count())
            { auto& operand=display.Paramiters[reference.Argument].ParamiterText; operand=Fields[reference.Index].IsGlobal ? Fields[reference.Index].Name : AssemblyProgram::GlobalName(Owner,Fields[reference.Index].Name); }
        }
        if (display.Kind==AssemblyInstruction::Call && display.Paramiters.Count())
            for (const auto& callee:Callees) if (display.Paramiters[0].ParamiterText.Equals(callee.Symbol) && callee.Owner.Length())
            { Text name=CName(callee.Owner); name.Append("_"); name.Append(CName(callee.Declaration->Name).CStr()); display.Paramiters[0].ParamiterText=name; }
        for(auto& parameter:display.Paramiters)for(const auto& callback:Callbacks)if(parameter.ParamiterText.Equals(callback.Symbol)){parameter.ParamiterText=callback.Receiver.Length()?callback.Receiver:callback.Owner;parameter.ParamiterText.Append(".");parameter.ParamiterText.Append(callback.Name);}
        if (display.Kind!=AssemblyInstruction::Label) result.Append("    ");
        result.Append(display.Generate().CStr()); result.Append("\n");
    }
    result.Append("}\n"); return result;
}
const IContainer* NodeLowerer::FindOwner(const Source& source,const NodeDeclaration& target)
{
    const IContainer* found=nullptr;
    if(FunctionLookup::CachedOwner(source,target,found))return found;
    const auto visit=[&](auto&& self,const Source::Anchor& anchor,const IContainer* parent) -> void
    {
        const auto* container=dynamic_cast<const IContainer*>(anchor.Get()); if (!container) return;
        if (container==&target) { found=parent; return; }
        for (const auto& property:container->Properties)
        {
            const auto* prop=static_cast<const PropertyDeclaration*>(property.Get());
            if (prop->GetGetter()==&target || prop->GetSetter()==&target) { found=container; return; }
        }
        for (const auto& child:container->Declarations) self(self,child,container);
    };
    for (const auto& anchor:source.Anchors) visit(visit,anchor,nullptr);
    return found;
}
NodeLowerer::Module NodeLowerer::LowerModule(const Source& source,bool optimize,const CompilationScheduler* scheduler,bool executable)
{
    if(!source.HasErrors())
    {
        AttributeValidation::Issue attributeIssue;
        if(!AttributeValidation::Validate(source,attributeIssue))
        {
            Module result;result.SourceOwners=source.Anchors;result.Error=attributeIssue.Message;
            result.Position.Declaration=attributeIssue.Declaration;result.Position.Line=attributeIssue.Line;result.Position.Column=attributeIssue.Column;return result;
        }
        DeclarationValidation::Issue issue;
        if(!DeclarationValidation::Validate(source,issue))
        {
            Module result;result.SourceOwners=source.Anchors;result.Error=issue.Message;result.Position.Declaration=issue.Declaration;
            if(issue.Declaration)
            {
                // A qualified name spans several tokens (UI, '.', Component).
                // Match that sequence so a dependency error keeps its real file.
                decltype(Tokenizer::Tokenize(issue.Token)) wanted,actual;
                for(const auto& token:Tokenizer::Tokenize(issue.Token))if(!token.IsTrivia()&&token.kind!=Tokenizer::Token::EndOfFile)wanted.Add(token);
                for(const auto& token:Tokenizer::Tokenize(issue.Declaration->Generate()))if(!token.IsTrivia()&&token.kind!=Tokenizer::Token::EndOfFile)actual.Add(token);
                for(size_t n=0;wanted.Count()&&n+wanted.Count()<=actual.Count();++n)
                {
                    bool matches=true;for(size_t k=0;k<wanted.Count();++k)if(!actual[n+k].text.Equals(wanted[k].text)){matches=false;break;}
                    if(matches){result.Position.Line=actual[n].line+1;result.Position.Column=actual[n].col+1;break;}
                }
            }
            return result;
        }
    }
    if(!source.TemplatesExpanded && TemplateExpander::Needed(source))
    {
        auto expanded=TemplateExpander::Expand(source);if(!expanded.Success){Module result;result.Error=expanded.Error;return result;}
        auto result=LowerModule(*expanded.SourceFile,optimize,scheduler,executable);result.ExpandedSource=expanded.SourceFile;return result;
    }
    FunctionLookup::CompilationScope lookupScope(source);
    Builder::CacheScope bodyScope(source);
    Module result; result.SourceOwners=source.Anchors;
    struct PendingFunction
    {
        const NodeDeclaration* Node;
        const IContainer* Owner;
        Text Prefix,CallableOwner;
        bool Exported;
    };
    VEUtils::Array<PendingFunction> pending;
    if (source.HasErrors()) { result.Error=Text("Cannot lower a module with parse errors."); return result; }
    if(!executable)
    {
        const auto entries=ProgramEntry::Collect(source);
        if(entries.Count())
        {
            result.Error=Text("[ProgramEnttry] is not allowed in library builds. Remove the attribute and call the library node explicitly from the host.");
            result.Position.Declaration=entries[0].Declaration;
            for(const auto& token:Tokenizer::Tokenize(entries[0].Declaration->Generate()))if(token.kind==Tokenizer::Token::Identifier&&token.text.Equals(Text("ProgramEnttry"))){result.Position.Line=token.line+1;result.Position.Column=token.col+1;break;}
            return result;
        }
    }
    const IContainer* invalidEntry=nullptr;
    if (executable&&!ProgramEntry::Find(source,result.ProgramEntryOwner,result.Error,&invalidEntry))
    {
        result.Position.Declaration=invalidEntry;
        if(invalidEntry)for(const auto& token:Tokenizer::Tokenize(invalidEntry->Generate()))
            if(token.kind==Tokenizer::Token::Identifier&&token.text.Equals(Text("ProgramEnttry")))
            {result.Position.Line=token.line+1;result.Position.Column=token.col+1;break;}
        return result;
    }
    const auto visit=[&](auto&& self,const Source::Anchor& anchor,const IContainer* parent,const Text& prefix,bool inheritedExport) -> bool
    {
        const auto* container=dynamic_cast<const IContainer*>(anchor.Get()); if (!container) return true;
        if(container->GetKind()==IContainer::ContainerKind::Tag)return true; // Metadata has no executable body or runtime storage.
        if(container->TemplateParameters.Count() || container->GetKind()==IContainer::ContainerKind::Blueprint){result.Templates.Add(anchor);return true;}
        bool exported=inheritedExport;
        for(const auto& section:container->Attributes) for(const auto& attribute:section.Attributes)
            if(attribute.Name.Equals(Text("Export"))) exported=true;
        if (container->IsCompilerDefault && !container->NativeLayout.NativeSymbol && container->GetKind()!=IContainer::ContainerKind::Struct && container->GetKind()!=IContainer::ContainerKind::Library) return true; // Keep value layouts and imported library storage; callable bodies remain demand-driven.
        if (const auto* node=dynamic_cast<const NodeDeclaration*>(container))
        {
            // Macros have no independently callable runtime body. Retain the
            // declaration for call-site expansion, just like dependent array and
            // Wildcard templates; an unused macro must not fail the whole file.
            if(node->Type==NodeDeclaration::Macro)
            { result.Templates.Add(anchor); return true; }
            Text callable=DeclarationNames::Qualify(*node,prefix);
            size_t dot=callable.Length(); while(dot && callable[dot-1]!='.') --dot;
            const Text callableOwner=dot ? callable.Substring(0,dot-1) : Text();
            if(node->Type==NodeDeclaration::Event)
            {
                if (!ExternalSignature::Validate(*node,result.Error)) return false;
                Module::Event event;event.Declaration=anchor;event.Owner=callableOwner;event.Name=node->Name;
                result.Events.Add(event);return true;
            }
            for (size_t p=0;p<node->Pins.Count();++p)
                if (node->GetPin(p)->DeclaredType.IsWildcard() && !node->IsClosedTemplateInstance)
                { result.Templates.Add(anchor); return true; }
            for(size_t p=0;p<node->Pins.Count();++p)
                for(const auto& token:Tokenizer::Tokenize(node->GetPin(p)->DeclaredType.ArrayShape))
                    if(token.kind==Tokenizer::Token::Identifier){result.Templates.Add(anchor);return true;}
            pending.Add(PendingFunction{node,parent,prefix,callableOwner,exported});
            // Reserve stable output order before any worker starts. Accessors
            // can rename these placeholders without depending on completion order.
            result.Functions.Add(AssemblyProgram()); return true;
        }
        Text qualified=DeclarationNames::Qualify(*container,prefix);
        Data data; data.Declaration=container; data.Name=qualified; data.Kind=container->GetKind();data.LiteralArrayField=container->LiteralArrayField; data.IsExported=exported;
        const auto text=container->Generate(); const auto tokens=Tokenizer::Tokenize(text);
        int round=0,square=0;
        for (const auto& token:tokens)
        {
            if (token.text.Equals(Text("{")) && !round && !square) break;
            data.Header.Append(token.text.CStr());
            if (token.text.Equals(Text("("))) ++round; else if (token.text.Equals(Text(")"))) --round;
            if (token.text.Equals(Text("["))) ++square; else if (token.text.Equals(Text("]"))) --square;
        }
        if (container->GetKind()!=IContainer::ContainerKind::Library)
        {
            Text base; bool bases=false; int bracket=0;
            const auto headerTokens=Tokenizer::Tokenize(data.Header);
            for (const auto& token:headerTokens)
            {
                if (token.text.Equals(Text("["))) ++bracket;
                if (!bracket && token.text.Equals(Text(":"))) { bases=true; continue; }
                if (bases && !bracket && token.text.Equals(Text(",")))
                { if (base.Length()) data.Bases.Add(TypeInfo::FromName(base.CStr())); base.Clear(); continue; }
                if (bases && !token.IsTrivia() && token.kind!=Tokenizer::Token::EndOfFile) base.Append(token.text.CStr());
                if (token.text.Equals(Text("]"))) --bracket;
            }
            if (base.Length()) data.Bases.Add(TypeInfo::FromName(base.CStr()));
        }
        if (const auto* structure=dynamic_cast<const StructDeclaration*>(container))
        {
            if(structure->IsUnion){TypeInfo type;structure->TryGetTypeInfo(type);type.Name=qualified;MemoryLayout::Info layout;if(!MemoryLayout::Get(type,&source,structure,layout)){result.Error=Text("Union members require fixed, non-owning value storage: ");result.Error.Append(qualified);return false;}}
            data.Bases=structure->BaseTypes;
            for(auto& base:data.Bases) base=FunctionLookup(source,structure).ResolveType(base);
            if (structure->HasLiteralBase)
            {
                AssemblyProgram::Field storage; storage.Name=Text("self"); storage.Owner=qualified;
                storage.Type=structure->LiteralBase; storage.IsImplicitLiteral=true;
                data.Fields.Add(storage);
            }
        }
        for (size_t i=0;i<container->Fields.Count();++i)
        { const auto* field=container->GetField(i); AssemblyProgram::Field copy; copy.IsGlobal=data.Kind==IContainer::ContainerKind::Library; copy.Name=copy.IsGlobal ? AssemblyProgram::GlobalName(qualified,field->Name) : field->Name; copy.Owner=qualified; copy.Type=FunctionLookup(source,container).ResolveType(field->DeclaredType); copy.IsReadOnly=field->IsConst; copy.Declaration=field; data.Fields.Add(copy); }
        result.Containers.Add(static_cast<Data&&>(data));
        if (container->IsCompilerDefault)
        {
            for(const auto& child:container->Declarations)if(static_cast<IContainer*>(child.Get())->CompilerValueOperation!=IContainer::ValueOperation::None)if(!self(self,child,container,qualified,exported))return false;
            return true;
        }
        for (const auto& child:container->Declarations) if (!self(self,child,container,qualified,exported)) return false;
        for (const auto& property:container->Properties)
        {
            const auto* prop=static_cast<const PropertyDeclaration*>(property.Get());
            for (int a=0;a<2;++a)
            {
                const auto& accessor=a ? prop->Setter : prop->Getter; if (!accessor) continue;
                const size_t index=result.Functions.Count();
                if (!self(self,accessor,container,qualified,exported)) return false;
                result.Functions[index].Name=prop->Name; result.Functions[index].Name.Append(accessor.Get()==prop->Getter.Get() ? "_get" : "_set");
            }
        }
        return true;
    };
    for (const auto& anchor:source.Anchors) if (!visit(visit,anchor,nullptr,Text(),false)) return result;
    // Discover the immutable work list before dispatching. Workers never resize
    // shared arrays and publish only to their own result slot.
    VEUtils::Array<Result> compiled;compiled.Resize(pending.Count());
    struct Batch
    {
        const Source* Symbols;
        const VEUtils::Array<PendingFunction>* Pending;
        VEUtils::Array<Result>* Results;
        bool Optimize,Isolated;
    } batch{&source,&pending,&compiled,optimize,scheduler && scheduler->Run};
    const auto compile=[](void* data,size_t n)
    {
        auto& b=*static_cast<Batch*>(data);const auto& task=(*b.Pending)[n];
        const auto run=[&]()
        {
            auto lowered=LowerOwned(*task.Node,task.Owner,b.Optimize,nullptr,b.Symbols,false,true);
            if(lowered.Success)
            {
                auto& function=lowered.Optimized;function.IsExported=task.Exported;function.Owner=task.CallableOwner;
                if(function.ReceiverType.Length()){function.ReceiverType=CName(task.Prefix);function.ReceiverType.Append("Data");}
                // No validation job may see unresolved operand/type metadata.
                AssemblyValidator::Context context;context.Symbols=b.Symbols;context.Owner=task.Owner;context.Scope=task.Node;
                auto valid=AssemblyValidator::Validate(function,context);
                if(!valid.Success){lowered.Success=false;lowered.Error=valid.Failure.Message;lowered.Position=ValidationPosition(*task.Node,function,valid.Failure);}
            }
            (*b.Results)[n]=static_cast<Result&&>(lowered);
        };
        try
        {
            if(b.Isolated)
            {
                FunctionLookup::CompilationScope lookup(*b.Symbols);
                Builder::CacheScope bodies(*b.Symbols);
                run();
            }
            else run();
        }
        catch(...){(*b.Results)[n].Success=false;(*b.Results)[n].Error=Text("Function compilation failed with an exception.");}
    };
    if(batch.Isolated && pending.Count())scheduler->Run(scheduler->Context,pending.Count(),compile,&batch);
    else for(size_t n=0;n<pending.Count();++n)compile(&batch,n);
    // Merge in source order, preserving accessor names and deterministic errors.
    for(size_t n=0;n<compiled.Count();++n)
    {
        auto& output=compiled[n];const auto& task=pending[n];
        if(!output.Success)
        {result.Error=task.Prefix;result.Error.Append(".");result.Error.Append(task.Node->Name.CStr());result.Error.Append(": ");result.Error.Append(output.Error.CStr());result.Position=output.Position;return result;}
        if(result.Functions[n].Name.Length())output.Optimized.Name=result.Functions[n].Name;
        result.Functions[n]=static_cast<AssemblyProgram&&>(output.Optimized);
    }
    // Captured-array callables retain their concrete signature and lexical context.
    // Materialize their body instead of treating an unbuilt signature as a host event.
    struct CapturedBody {const NodeDeclaration* Target=nullptr;const NodeDeclaration* Concrete=nullptr;Text Spelling;Text LiteralBase;};
    VEUtils::Array<CapturedBody> capturedBodies;
    for(size_t index=0;index<result.Functions.Count();++index)
    {
        const auto callees=result.Functions[index].Callees;
        for(const auto& callee:callees)
        {
            if(!callee.Declaration||callee.Declaration==callee.TargetDeclaration||callee.Declaration->Type==NodeDeclaration::Event)continue;
            bool known=false;for(const auto& function:result.Functions)if(function.Declaration==callee.Declaration)known=true;if(known)continue;
            // Repeated count-specialized calls with the same lexical target and
            // concrete source share one body. Otherwise C++ emits duplicate
            // overloads and the VM needlessly compiles identical signatures.
            const Text spelling=callee.Declaration->Generate();const NodeDeclaration* canonical=nullptr;
            for(const auto& body:capturedBodies)if(body.Target==callee.TargetDeclaration&&body.Spelling.Equals(spelling)&&body.LiteralBase.Equals(callee.Declaration->LiteralBaseField)){canonical=body.Concrete;break;}
            if(canonical)
            {
                for(auto& linked:result.Functions[index].Callees)if(linked.Declaration==callee.Declaration)linked.Declaration=canonical;
                for(auto& instruction:result.Functions[index].Code)for(auto& operand:instruction.Paramiters)if(operand.CallableDeclaration==callee.Declaration)operand.CallableDeclaration=canonical;
                continue;
            }
            const auto* owner=callee.TargetDeclaration?FindOwner(source,*callee.TargetDeclaration):nullptr;
            auto lowered=LowerOwned(*callee.Declaration,owner,optimize,nullptr,&source,false,false,callee.TargetDeclaration);
            if(!lowered.Success){result.Error=lowered.Error;result.Position=lowered.Position;return result;}
            lowered.Optimized.SpecializationKey=TypeFormat::SyntheticName(callee.Declaration->Generate());
            if(owner)lowered.Optimized.Owner=DeclarationNames::Qualified(&source,*owner);
            CapturedBody body;body.Target=callee.TargetDeclaration;body.Concrete=callee.Declaration;body.Spelling=spelling;body.LiteralBase=callee.Declaration->LiteralBaseField;capturedBodies.Add(body);
            result.Functions.Add(static_cast<AssemblyProgram&&>(lowered.Optimized));
        }
    }
    // Flatten storage by declaration, retaining each field's original owner.
    VEUtils::Array<unsigned char> states;
    for (size_t i=0;i<result.Containers.Count();++i) states.Add(0);
    const auto flatten=[&](auto&& self,size_t index)->bool
    {
        auto& data=result.Containers[index];
        if (data.Kind!=IContainer::ContainerKind::Struct || states[index]==2) return true;
        if (states[index]==1) { result.Error=Text("Cyclic struct extension: "); result.Error.Append(data.Name.CStr()); return false; }
        states[index]=1;
        for (const auto& base:data.Bases)
        {
            size_t found=static_cast<size_t>(-1), matches=0;
            Text sibling; size_t dot=data.Name.Length(); while (dot && data.Name[dot-1]!='.') --dot;
            if (dot) { sibling=data.Name.Substring(0,dot); sibling.Append(base.Name.CStr()); }
            // Prefer a sibling in the declaring scope, then an exact qualified/root name.
            for (size_t pass=0;pass<2 && !matches;++pass)
                for (size_t i=0;i<result.Containers.Count();++i)
                    if ((pass==0 && sibling.Length() && result.Containers[i].Name.Equals(sibling)) ||
                        (pass==1 && result.Containers[i].Name.Equals(base.Name))) { found=i; ++matches; }
            if (matches!=1 || result.Containers[found].Kind!=IContainer::ContainerKind::Struct)
            { result.Error=Text("Unknown, ambiguous or non-struct extension base: "); result.Error.Append(base.Name.CStr()); return false; }
            if (!self(self,found)) return false;
            for (const auto& inherited:result.Containers[found].Fields)
            {
                auto field=inherited; field.IsInherited=true;
                data.Fields.Add(field);
            }
        }
        for (size_t i=0;i<data.Fields.Count();++i)
            for (size_t j=0;j<i;++j) if (data.Fields[i].Name.Equals(data.Fields[j].Name))
            { result.Error=Text("Duplicate field in flattened struct "); result.Error.Append(data.Name.CStr()); result.Error.Append(": "); result.Error.Append(data.Fields[i].Name.CStr()); return false; }
        states[index]=2; return true;
    };
    for (size_t i=0;i<result.Containers.Count();++i) if (!flatten(flatten,i)) return result;
    for (size_t i=0;i<result.Containers.Count();++i) if (result.Containers[i].Kind==IContainer::ContainerKind::Library)
        for (const auto& field:result.Containers[i].Fields)
            for (size_t j=0;j<i;++j) if (result.Containers[j].Kind==IContainer::ContainerKind::Library)
                for (const auto& other:result.Containers[j].Fields) if (field.Name.Equals(other.Name))
                { result.Error=Text("Library global symbol collision: "); result.Error.Append(field.Name.CStr()); return result; }
    result.Success=true; return result;
}
AssemblyProgram::Text NodeLowerer::Module::Generate() const
{
    Text output;
    if (!Success) return output;
    Source layoutSource;layoutSource.Anchors=SourceOwners;VoidScriptRuntime::RuntimeTypeRegistry layouts(*this,layoutSource);
    output.Append(VoidScriptRuntime::RuntimeTypeRegistry::CoreDeclarations());
    if (ProgramEntryOwner.Length()) { output.Append("// Program entry: "); output.Append(ProgramEntryOwner.CStr()); output.Append(".main(out int errorcode)\n"); }
    else output.Append("// Library module; no automatic program entry.\n");
    for (const auto& data:Containers)
    {
        if (data.Kind==IContainer::ContainerKind::Enum || data.Kind==IContainer::ContainerKind::Interface)
        { output.Append(data.Declaration->Generate().CStr()); output.Append("\n"); continue; }
        if (data.Kind==IContainer::ContainerKind::Library)
        {
            for (const auto& field:data.Fields) AppendGlobalField(output,field);
            if (data.Fields.Count()) output.Append("\n");
            continue;
        }
        if(data.Declaration && data.Declaration->NativeLayout.NativeSymbol)
        {
            output.Append("// native C++ record; size ");
            output.Append(NumberName("",data.Declaration->NativeLayout.NativeSize).CStr());
            output.Append(", alignment "); output.Append(NumberName("",data.Declaration->NativeLayout.NativeAlignment).CStr());
            output.Append("\nstruct "); output.Append(CName(data.Name).CStr()); output.Append("; // storage defined by native reflection\n\n");
            continue;
        }
        const auto* runtimeType=layouts.Find(data.Name.CStr());
        if(runtimeType&&(runtimeType->Flags&VE_TypeInfo::LayoutKnown))output.Append(VoidScriptRuntime::RuntimeTypeRegistry::LayoutAttribute(data.Kind==IContainer::ContainerKind::Graph?"payload":"struct",data.Kind==IContainer::ContainerKind::Graph?runtimeType->PayloadSize:runtimeType->Size,data.Kind==IContainer::ContainerKind::Graph?runtimeType->PayloadAlignment:runtimeType->Alignment));
        output.Append("// source container: ");
        for (size_t i=0;i<data.Header.Length();++i) { const char ch=data.Header[i]=='\n' || data.Header[i]=='\r' ? ' ' : data.Header[i]; output.Append(&ch,1); }
        output.Append("\nstruct "); output.Append(CName(data.Name).CStr());
        if (data.Kind!=IContainer::ContainerKind::Struct) output.Append("Data");
        for (size_t i=0;data.Kind!=IContainer::ContainerKind::Struct && i<data.Bases.Count();++i)
        {
            output.Append(i ? ", " : " : ");
            const auto& base=data.Bases[i]; output.Append(base.Name.CStr());
            for (const auto& candidate:Containers) if (candidate.Name.Equals(base.Name) && candidate.Kind==IContainer::ContainerKind::Graph) output.Append("Data");
        }
        output.Append("\n{\n");
        for (const auto& field:data.Fields)
        {
            // Field source retains initializers, access/attributes and array shape.
            if (field.Declaration && field.Declaration->HasExplicitAccessibility)
            {
                const char* access=field.Declaration->Accessibility==VariableDeclaration::Access::Public ? "public" :
                    field.Declaration->Accessibility==VariableDeclaration::Access::Private ? "private" :
                    field.Declaration->Accessibility==VariableDeclaration::Access::Protected ? "protected" : "internal";
                output.Append(access); output.Append(":\n");
            }
            output.Append("    ");output.Append(layouts.FieldAttribute(runtimeType,field.Declaration?field.Declaration->Name.CStr():field.Name.CStr()));
            if (field.Declaration) output.Append(field.Declaration->Generate().CStr());
            else { output.Append(TypeName(field.Type).CStr()); output.Append(" "); output.Append(field.Name.CStr()); output.Append("; // implicit literal storage"); }
            output.Append("\n");
        }
        output.Append("};\n");
        if(data.Kind==IContainer::ContainerKind::Graph){Text payload=CName(data.Name);payload.Append("Data");output.Append(layouts.GraphDeclarations(CName(data.Name),payload,runtimeType));}
        output.Append("\n");
    }
    for(const auto& event:Events)
    {
        output.Append("// function-pointer declaration; owner: ");output.Append(event.Owner.CStr());output.Append("\n");
        output.Append(event.Declaration->Generate().CStr());output.Append("\n");
    }
    for (const auto& function:Functions) { output.Append(function.GenerateStructured(false).CStr()); output.Append("\n"); }
    return output;
}

#pragma once
#include "Lookup.h"
#include "../ASM/Validator.h"
#include "../ASM/MemoryLayout.h"
#include "../Text/TypeFormatParser.h"

// Source-level specialization precedes ordinary node generation. The original
// editor source is never mutated; all generated anchors belong to the module.
class TemplateExpander
{
public:
    using Text=FunctionLookup::Text;
    struct Result {bool Success=false,Changed=false;Text Error;VEUtils::SharedObject<Source> SourceFile;};
private:
    Source& _source;Text& _error;
    struct Instance {Text Key,Name;Source::Anchor Declaration;};
    VEUtils::Array<Instance> _instances;
    size_t _depth=0;
    bool Fail(const char* message){_error=Text(message);return false;}
    static bool Is(const Tokenizer::Token& token,const char* text){return token.text.Equals(Text(text));}
    static size_t Skip(const TypeFormat::Tokens& tokens,size_t n){while(n<tokens.Count()&&tokens[n].IsTrivia())++n;return n;}
    static size_t AngleEnd(const TypeFormat::Tokens& tokens,size_t at)
    {size_t depth=0;for(size_t n=at;n<tokens.Count();++n){if(Is(tokens[n],"<"))++depth;else if(Is(tokens[n],">")&&depth&&!--depth)return n+1;}return SIZE_MAX;}
    static Text Join(const TypeFormat::Tokens& tokens,size_t first,size_t end)
    {Text text;for(size_t n=first;n<end;++n)text.Append(tokens[n].text);return text;}
    static Text Spelling(const TypeInfo& type){if(type.Format)return type.Format->Spelling(type.Format->Root);Text text=type.Name;text.Append(type.ArrayShape);return text;}
    static void ContainerMetadata(const IContainer& from,IContainer& to)
    {
        to.IsReadOnlySource=from.IsReadOnlySource;to.IsCompilerDefault=from.IsCompilerDefault;to.NativeLayout=from.NativeLayout;to.NativeDescriptor=from.NativeDescriptor;to.NativeBases=from.NativeBases;
        for(const auto& anchor:to.Fields){auto* field=static_cast<VariableDeclaration*>(anchor.Get());for(const auto& oldAnchor:from.Fields){const auto* old=static_cast<const VariableDeclaration*>(oldAnchor.Get());if(!old->Name.Equals(field->Name))continue;
            if(!field->DeclaredType.Name.Equals(old->DeclaredType.Name)||!field->DeclaredType.ArrayShape.Equals(old->DeclaredType.ArrayShape))break;
            field->DeclaredType=old->DeclaredType;field->DeclaredType.SymbolId=0;
            if(field->DeclaredType.Format){field->DeclaredType.Format=decltype(field->DeclaredType.Format)(new TypeFormat(*field->DeclaredType.Format));for(auto& node:field->DeclaredType.Format->Nodes)node.Type.SymbolId=0;}break;}}
        for(const auto& child:to.Declarations)if(auto* output=dynamic_cast<IContainer*>(child.Get()))for(const auto& old:from.Declarations)if(const auto* input=dynamic_cast<const IContainer*>(old.Get()))if(input->Name.Equals(output->Name)&&input->GetKind()==output->GetKind()){ContainerMetadata(*input,*output);break;}
    }
    static void Metadata(const Source::Anchor& before,const Source::Anchor& after)
    {
        after->IsReadOnlySource=before->IsReadOnlySource;
        auto* from=dynamic_cast<IContainer*>(before.Get());auto* to=dynamic_cast<IContainer*>(after.Get());if(!from||!to)return;
        to->IsCompilerDefault=from->IsCompilerDefault;to->NativeLayout=from->NativeLayout;
        for(size_t n=0;n<from->Fields.Count()&&n<to->Fields.Count();++n)
        {
            auto* old=from->GetField(n);auto* field=to->GetField(n);field->DeclaredType=old->DeclaredType;field->DeclaredType.SymbolId=0;
            if(field->DeclaredType.Format){field->DeclaredType.Format=decltype(field->DeclaredType.Format)(new TypeFormat(*field->DeclaredType.Format));for(auto& node:field->DeclaredType.Format->Nodes)node.Type.SymbolId=0;}
        }
        for(size_t n=0;n<from->Declarations.Count()&&n<to->Declarations.Count();++n)Metadata(from->Declarations[n],to->Declarations[n]);
    }
    const IContainer* Definition(const Text& name,const IContainer* scope)
    {
        const auto type=FunctionLookup(_source,scope).ResolveType(TypeInfo::FromName(name.CStr()));
        if(!type.SymbolId)return nullptr;
        const auto* declaration=reinterpret_cast<const IContainer*>(type.SymbolId);
        return declaration->TemplateParameters.Count()?declaration:nullptr;
    }
    bool Concrete(TypeInfo& type,const IContainer* scope)
    {
        if(!type.Format && (type.Template || (!type.IsBuiltin()&&Definition(type.Name,scope))))
        {
            TemplateUse use;if(type.Template)use=*type.Template;else use.Name=type.Name;
            Text name;if(!Instantiate(use,scope,name))return false;
            type=TypeInfo::FromName(name.CStr());return true;
        }
        if(type.Format)
        {
            auto tree=VEUtils::SharedObject<TypeFormat>(new TypeFormat(*type.Format));
            for(auto& node:tree->Nodes)if(node.Form==TypeFormat::Kind::Named && (node.Type.Template || (!node.Type.IsBuiltin()&&Definition(node.Type.Name,scope))))
            {if(!Concrete(node.Type,scope))return false;node.SourceName=node.Type.Name;}
            tree->Rebuild();type=tree->Nodes[tree->Root].Type;type.Format=tree;
        }
        return true;
    }
#include "BlueprintBaseExpander.inc"
#include "NamedBlueprintExpander.inc"
#include "MacroBlueprintPrepass.inc"
    bool Instantiate(const TemplateUse& supplied,const IContainer* scope,Text& name)
    {
        if(++_depth>64){--_depth;return Fail("Template instantiation exceeds 64 levels.");}
        TemplateUse use=supplied;const auto* definition=Definition(use.Name,scope);
        if(!definition){--_depth;return Fail("Cannot resolve template declaration.");}
        while(use.Arguments.Count()<definition->TemplateParameters.Count())
        {const auto& formal=definition->TemplateParameters[use.Arguments.Count()];if(!formal.IsType||!formal.Type.IsWildcard())break;TemplateUse::Argument argument;argument.IsType=true;argument.Type=TypeInfo::FromName("Wildcard");use.Arguments.Add(argument);}
        if(definition->TemplateParameters.Count()!=use.Arguments.Count()){--_depth;return Fail("Template argument count does not match declaration.");}
        VEUtils::Array<Text> arguments;Text key=DeclarationNames::Qualify(*definition,Text());key.Append("<");
        for(size_t n=0;n<use.Arguments.Count();++n)
        {
            const auto& formal=definition->TemplateParameters[n];const auto& argument=use.Arguments[n];
            if(formal.IsType!=argument.IsType){--_depth;return Fail("Template argument must match its declared type/value parameter.");}
            Text value;
            if(argument.IsType)
            {
                auto type=argument.Type;if(!Concrete(type,scope)){--_depth;return false;}
                TypeInfo resolved;Text error;if(!FunctionLookup(_source,scope).TryResolveType(type,resolved,error)){_error=error;--_depth;return false;}
                if(formal.Type.IsGenericCategory() && !formal.Type.AcceptsCategory(resolved)){--_depth;return Fail("Template type argument does not satisfy its type-category constraint.");}
                value=Spelling(resolved);
            }
            else
            {
                TypeInfo literal;if(!AssemblyValidator::TryLiteralType(argument.Value,literal) || !literal.IsInteger()) {--_depth;return Fail("Template value argument requires an integer literal.");}
                uint64_t number=0;size_t at=0;const auto& text=argument.Value;
                if(text.Length()>2 && text[0]=='0' && (text[1]=='x'||text[1]=='X'))
                {at=2;for(;at<text.Length();++at){const char c=text[at];unsigned digit=c>='0'&&c<='9'?unsigned(c-'0'):c>='a'&&c<='f'?unsigned(c-'a'+10):c>='A'&&c<='F'?unsigned(c-'A'+10):16;if(digit>=16)break;if(number>(UINT64_MAX-digit)/16){--_depth;return Fail("Template integer argument overflows.");}number=number*16+digit;}}
                else for(;at<text.Length()&&VEUtils::IsDigit(text[at]);++at){const auto digit=uint64_t(text[at]-'0');if(number>(UINT64_MAX-digit)/10){--_depth;return Fail("Template integer argument overflows.");}number=number*10+digit;}
                uint64_t maximum=UINT64_MAX;switch(formal.Type.Type){case TypeInfo::Kind::SignedByte:maximum=INT8_MAX;break;case TypeInfo::Kind::UnsignedByte:maximum=UINT8_MAX;break;case TypeInfo::Kind::SignedShort:maximum=INT16_MAX;break;case TypeInfo::Kind::UnsignedShort:maximum=UINT16_MAX;break;case TypeInfo::Kind::SignedInt:maximum=INT32_MAX;break;case TypeInfo::Kind::UnsignedInt:maximum=UINT32_MAX;break;case TypeInfo::Kind::SignedLong:maximum=INT64_MAX;break;default:break;}
                if(number>maximum){--_depth;return Fail("Template integer argument is outside its declared type range.");}
                value=TypeFormat::Index(size_t(number));
            }
            if(n)key.Append(",");key.Append(value);arguments.Add(value);
        }
        key.Append(">");
        for(const auto& instance:_instances)if(instance.Key.Equals(key)){name=instance.Name;--_depth;return true;}
        name=TypeFormat::SyntheticName(key);name.Append("_template");
        auto tokens=Tokenizer::Tokenize(definition->Generate());size_t keyword=0;
        while(keyword<tokens.Count()&&!Is(tokens[keyword],"graph")&&!Is(tokens[keyword],"struct")&&!Is(tokens[keyword],"library"))++keyword;
        if(keyword==tokens.Count()){--_depth;return Fail("Unsupported template declaration kind.");}
        const size_t declaredName=Skip(tokens,keyword+1),open=Skip(tokens,declaredName+1),end=AngleEnd(tokens,open);
        if(end==SIZE_MAX){--_depth;return Fail("Malformed template declaration header.");}
        size_t body=Skip(tokens,end);while(body<tokens.Count()&&!Is(tokens[body],"{"))++body;
        Text base;
        if(Skip(tokens,end)<body && Is(tokens[Skip(tokens,end)],":"))base=Join(tokens,Skip(tokens,Skip(tokens,end)+1),body);
        const auto replace=[&](const Text& text)->Text
        {
            Text output;for(const auto& token:Tokenizer::Tokenize(text))
            {
                bool done=false;if(token.kind==Tokenizer::Token::Identifier)
                {
                    for(size_t n=0;n<definition->TemplateParameters.Count();++n)if(token.text.Equals(definition->TemplateParameters[n].Name)){output.Append(arguments[n]);done=true;break;}
                    if(!done&&token.text.Equals(definition->Name)){output.Append(token.text);done=true;}
                }
                if(!done)output.Append(token.text);
            }return output;
        };
        Text storageType,parseError;TypeInfo arrayBase;bool arrayLiteral=false;
        if(!base.IsEmpty())
        {
            Text replaced=replace(base);auto baseTokens=Tokenizer::Tokenize(replaced);size_t start=Skip(baseTokens,0);
            if(start<baseTokens.Count()&&Is(baseTokens[start],"const"))
            {TypeFormat::Tokens raw;for(size_t n=Skip(baseTokens,start+1);n<baseTokens.Count();++n)raw.Add(baseTokens[n]);arrayLiteral=TypeFormatParser::Parse(raw,arrayBase,parseError)&&arrayBase.IsArray();}
            if(arrayLiteral)
            {
                if(!arrayBase.ArrayShape.Equals(Text("[]"))){--_depth;return Fail("Array implementation base storage must be unsized; dimensions belong to Make captures.");}
                auto element=arrayBase;if(element.Format)element=element.Format->SubType(element.Format->Nodes[element.Format->Root].Element);else element.ArrayShape.Clear();
                TypeInfo resolved;if(!FunctionLookup(_source,scope).TryResolveType(element,resolved,parseError)){_error=parseError;--_depth;return false;}
                if(resolved.Type==TypeInfo::Kind::Interface || resolved.IsGenericCategory()){--_depth;return Fail("Interfaces and abstract type categories cannot be array element storage types.");}
                storageType=Spelling(element);storageType.Append("[]");
            }
        }
        Text text=Join(tokens,0,declaredName);text.Append(name);
        if(!arrayLiteral)text.Append(replace(Join(tokens,end,body)));
        text.Append("{\n");
        text.Append(replace(Join(tokens,body+1,tokens.Count())));
        Source parsed;parsed.Parshe(text);
        if(parsed.HasErrors()||parsed.Anchors.Count()!=1){--_depth;return Fail("Cannot parse specialized template body.");}
        auto anchor=parsed.Anchors[0];auto* instance=static_cast<IContainer*>(anchor.Get());instance->IsClosedTemplateInstance=true;instance->SpecializationName=key;instance->TemplateDefinition=definition;
        instance->ClosedTemplate=VEUtils::SharedObject<TemplateUse>(new TemplateUse());instance->ClosedTemplate->Name=DeclarationNames::Qualified(&_source,*definition);
        for(size_t n=0;n<arguments.Count();++n)
        {
            TemplateUse::Argument argument;argument.IsType=definition->TemplateParameters[n].IsType;
            if(argument.IsType){Text error;if(!TypeFormatParser::Parse(Tokenizer::Tokenize(arguments[n]),argument.Type,error)){--_depth;return Fail("Cannot preserve concrete template argument metadata.");}}
            else argument.Value=arguments[n];instance->ClosedTemplate->Arguments.Add(argument);
        }
        if(arrayLiteral)instance->CompilerLiteralExtension=arrayBase;
        if(arrayLiteral)
        {
            for(const auto& section:instance->Attributes)for(const auto& attribute:section.Attributes)if(attribute.Name.Equals(Text("ArrayStorage")))
            {
                VEUtils::Array<Text> fields;for(const auto& token:attribute.Arguments)if(token.kind==Tokenizer::Token::Identifier)fields.Add(token.text);
                if(fields.Count()!=2){--_depth;return Fail("ArrayStorage requires data and size field names.");}
                instance->LiteralArrayField=fields[0];instance->ArrayCountField=fields[1];
            }
            // Value operations are compiler-generated ordinary callable functions.
            // Their raw-address API is intentionally available to ASM authors.
            auto element=arrayBase;if(element.Format)element=element.Format->SubType(element.Format->Nodes[element.Format->Root].Element);else element.ArrayShape.Clear();
            if(!ValueOperations(element,scope)){--_depth;return false;}
        }
        _instances.Add(Instance{key,name,anchor});_source.Anchors.Add(anchor);
        const bool okay=Process(*instance);
        if(okay&&!instance->LiteralArrayField.IsEmpty())
        {
            bool data=false,size=false;for(const auto& fieldAnchor:instance->Fields){const auto* field=static_cast<const VariableDeclaration*>(fieldAnchor.Get());const auto type=FunctionLookup(_source,instance).ResolveType(field->DeclaredType);if(field->Name.Equals(instance->LiteralArrayField))data=type.Type==TypeInfo::Kind::MemoryAddress&&!type.IsArray();if(field->Name.Equals(instance->ArrayCountField))size=type.Type==TypeInfo::Kind::UnsignedLong&&!type.IsArray();}
            if(!data||!size){--_depth;return Fail("ArrayStorage requires existing MemoryAddress data and ulong size fields.");}
        }
        if(okay && !instance->LiteralArrayField.IsEmpty() && definition->TemplateParameters.Count()==1 && definition->TemplateParameters[0].Type.IsWildcard())
        {
            auto element=FunctionLookup(_source,instance).ResolveType(instance->ClosedTemplate->Arguments[0].Type);
            if(element.IsWildcard())
            {
                instance->RuntimeTemplateFallback=true;TypeInfo buffer;Text error;
                if(!TypeFormatParser::Parse(Tokenizer::Tokenize(Text("Wildcard[1]")),buffer,error,true)){--_depth;return Fail("Cannot construct runtime Array fallback buffer metadata.");}
                Text constructor;if(!SelectConstructor(*instance,buffer,constructor)){--_depth;return false;}
            }
        }
        --_depth;return okay;
    }
    bool ValueOperations(const TypeInfo& input,const IContainer* scope)
    {
        const auto type=FunctionLookup(_source,scope).ResolveType(input);
        IContainer* owner=type.SymbolId?const_cast<IContainer*>(reinterpret_cast<const IContainer*>(type.SymbolId)):nullptr;
        if(!owner)for(const auto& anchor:_source.Anchors)if(auto* container=dynamic_cast<IContainer*>(anchor.Get()))if(container->Name.Equals(type.Name)){owner=container;break;}
        if(!owner)
        {
            Text declaration("library ");declaration.Append(type.Name);declaration.Append(" {} ");Source parsed;parsed.Parshe(declaration);
            if(parsed.HasErrors()||parsed.Anchors.Count()!=1)return Fail("Cannot declare compiler value operations for element type.");
            _source.Anchors.Add(parsed.Anchors[0]);owner=static_cast<IContainer*>(parsed.Anchors[0].Get());
        }
        // Generated lifecycle nodes are actual members of the type. Never add a
        // synthetic namespace or intercept a spelling such as T.Value.Copy.
        const auto add=[&](const Text& declaration,IContainer::ValueOperation operation)->bool
        {
            Source parsed;parsed.Parshe(declaration);
            if(parsed.HasErrors()||parsed.Anchors.Count()!=1)return Fail("Cannot declare type lifecycle node.");
            auto* node=static_cast<IContainer*>(parsed.Anchors[0].Get());
            node->CompilerValueOperation=operation;node->CompilerValueType=type;node->IsClosedTemplateInstance=true;
            owner->Declarations.Add(parsed.Anchors[0]);owner->Members.Add(parsed.Anchors[0]);return true;
        };
        const auto exists=[&](const char* name)->bool
        {
            for(const auto& member:owner->Declarations)if(static_cast<IContainer*>(member.Get())->Name.Equals(Text(name)))return true;
            for(const auto& anchor:_source.Anchors)if(const auto* other=dynamic_cast<const IContainer*>(anchor.Get()))if(DeclarationNames::Qualified(&_source,*other).Equals(type.Name))
                for(const auto& member:other->Declarations)if(static_cast<IContainer*>(member.Get())->Name.Equals(Text(name)))return true;
            return false;
        };
        const auto typed=Spelling(type);
        if(!exists("SizeOf")&&!add(Text("asm SizeOf(out ulong value) pure {ret;}"),IContainer::ValueOperation::SizeOf))return false;
        if(!exists("Equles"))
        {
            Text declaration("asm Equles(in const ");declaration.Append(typed);declaration.Append("& A,in const ");declaration.Append(typed);declaration.Append("& B,out bool value) pure {ret;}");
            if(!add(declaration,IContainer::ValueOperation::Equals))return false;
        }
        if(type.Type!=TypeInfo::Kind::Graph)
        {
            if(type.Type==TypeInfo::Kind::Struct&&!exists("Make")){Text declaration("asm Make(out ");declaration.Append(typed);declaration.Append(" value) pure {ret;}");if(!add(declaration,IContainer::ValueOperation::Make))return false;}
            if(!exists("Copy"))
            {
                Text declaration("asm Copy(in ");declaration.Append(typed);declaration.Append("& this,in const ");declaration.Append(typed);declaration.Append("& source){ret;}");
                if(!add(declaration,IContainer::ValueOperation::Copy))return false;
            }
            if(!exists("Destroy"))
            {
                Text declaration("asm Destroy(in ");declaration.Append(typed);declaration.Append("& this){ret;}");
                if(!add(declaration,IContainer::ValueOperation::Destroy))return false;
            }
        }
        return true;
    }
    bool BufferExpression(const VariableDeclaration& field,TypeInfo& buffer)
    {
        if(!field.Default || field.Default->IsArray || field.Default->IsGroup)return false;
        Text error;if(TypeFormatParser::Parse(field.Default->Tokens,buffer,error,true))return buffer.IsArray();
        bool bracket=false,call=false;for(const auto& token:field.Default->Tokens){bracket=bracket||Is(token,"[");call=call||Is(token,"(");}
        if(bracket&&!call){_error=Text("Invalid array construction shape: ");_error.Append(error);}return false;
    }
    bool SelectConstructor(IContainer& implementation,const TypeInfo& buffer,Text& name)
    {
        if(!buffer.Format)return Fail("Constructor buffer shape metadata is missing.");
        const auto& actual=buffer.Format->Nodes[buffer.Format->Root];size_t total=0;
        if(!buffer.Format->FixedCount(buffer.Format->Root,total)||!actual.Dimensions.Count())return Fail("Constructor dimensions must be positive compile-time counts.");
        const auto element=buffer.Format->SubType(actual.Element);NodeDeclaration* chosen=nullptr;FunctionLookup::ArrayBindings captured;size_t best=SIZE_MAX;bool ambiguous=false;
        const size_t definitions=implementation.Declarations.Count();
        for(size_t n=0;n<definitions;++n)
        {
            auto* candidate=dynamic_cast<NodeDeclaration*>(implementation.Declarations[n].Get());if(!candidate || !candidate->Name.Equals(Text("Make")) || candidate->Pins.Count()!=1)continue;
            const auto* pin=candidate->GetPin(0);if(pin->Flow!=VariableDeclaration::Direction::In || !pin->IsConst || !pin->DeclaredType.IsArray())continue;
            TypeInfo expected=pin->DeclaredType;expected.ArrayShape.Clear();expected.Format.Reset();
            if(!expected.Name.Equals(element.Name))continue;
            auto shape=Tokenizer::Tokenize(pin->DeclaredType.ArrayShape);VEUtils::Array<Tokenizer::Token> dims;for(const auto& token:shape)if(token.kind==Tokenizer::Token::Identifier||token.kind==Tokenizer::Token::Number)dims.Add(token);
            if(!dims.Count() || (dims.Count()!=1 && dims.Count()!=actual.Dimensions.Count()))continue;
            FunctionLookup::ArrayBindings binding;bool valid=true;size_t literals=0;
            for(size_t d=0;d<dims.Count();++d)
            {
                const size_t value=dims.Count()==1?total:size_t(actual.Dimensions[d].Value);
                if(dims[d].kind==Tokenizer::Token::Number){if(!dims[d].text.Equals(TypeFormat::Index(value)))valid=false;else ++literals;continue;}
                bool found=false;for(const auto& old:binding)if(old.Name.Equals(dims[d].text)){if(old.Count!=value)valid=false;found=true;}
                if(!found){FunctionLookup::ArrayBinding capture;capture.Name=dims[d].text;capture.Count=value;binding.Add(capture);}
            }
            if(!valid)continue;const size_t rank=(dims.Count()==actual.Dimensions.Count()?0:1000)+(dims.Count()-literals);
            if(rank<best){best=rank;chosen=candidate;captured=binding;ambiguous=false;}else if(rank==best)ambiguous=true;
        }
        if(!chosen)return Fail("No Make constructor matches the buffer element type and dimension captures.");
        if(ambiguous)return Fail("Ambiguous Make dimension capture; capture names do not distinguish overloads.");
        Text key=chosen->Generate();key.Append(buffer.ArrayShape);name=TypeFormat::SyntheticName(key);name.Append("_Make");
        for(const auto& child:implementation.Declarations)if(static_cast<IContainer*>(child.Get())->Name.Equals(name))return true;
        Text error;auto specialized=FunctionLookup::SpecializeArrays(*chosen,captured,error);if(!specialized){_error=error;return false;}
        auto* node=static_cast<NodeDeclaration*>(specialized.Get());node->Name=name;node->Build();node->IsClosedTemplateInstance=true;node->CompilerArrayConstructor=true;
        for(size_t p=0;p<node->Pins.Count();++p)if(node->GetPin(p)->DeclaredType.IsArray())
        {auto* pin=node->GetPin(p);TypeInfo descriptor;Text descriptorError;if(!TypeFormatParser::Parse(Tokenizer::Tokenize(Spelling(pin->DeclaredType)),descriptor,descriptorError,true))return Fail("Cannot preserve captured buffer descriptor.");pin->DeclaredType=descriptor;}
        implementation.Declarations.Add(specialized);implementation.Members.Add(specialized);return true;
    }
    bool Field(VariableDeclaration& field,IContainer& owner)
    {
        TypeInfo buffer;bool hasBuffer=BufferExpression(field,buffer);Text selected;if(!_error.IsEmpty())return false;
        for(const auto& section:field.Attributes)for(const auto& attribute:section.Attributes)if(attribute.Name.Equals(Text("UseTemplate")))
        {
            for(const auto& token:attribute.Arguments)if(token.kind==Tokenizer::Token::Identifier && !token.text.Equals(Text("typeof"))){if(!selected.IsEmpty())selected.Append(".");selected.Append(token.text);}
        }
        if(!selected.IsEmpty())
        {
            if(!field.DeclaredType.IsArray())return Fail("UseTemplate currently requires an array format.");
            if(field.DeclaredType.Format)buffer=field.DeclaredType;
            else{Text error;if(!TypeFormatParser::Parse(Tokenizer::Tokenize(Spelling(field.DeclaredType)),buffer,error,true))return Fail("Invalid constructor buffer format.");}
            TemplateUse use;use.Name=selected;TemplateUse::Argument argument;argument.Type=buffer.Format->SubType(buffer.Format->Nodes[buffer.Format->Root].Element);use.Arguments.Add(argument);
            Text name;if(!Instantiate(use,&owner,name))return false;field.DeclaredType=TypeInfo::FromName(name.CStr());hasBuffer=true;
        }
        else if(!Concrete(field.DeclaredType,&owner))return false;
        if(hasBuffer)
        {
            if(!Concrete(buffer,&owner))return false;
            const auto resolved=FunctionLookup(_source,&owner).ResolveType(field.DeclaredType);
            if(resolved.Type!=TypeInfo::Kind::Graph || !resolved.SymbolId)return Fail("An array buffer initializer requires a concrete graph implementation.");
            auto* implementation=const_cast<IContainer*>(reinterpret_cast<const IContainer*>(resolved.SymbolId));
            if(implementation->CompilerLiteralExtension.Name.IsEmpty())return Fail("Array construction requires an array-literal base on its implementation.");
            Text name;if(!SelectConstructor(*implementation,buffer,name))return false;
            auto construction=VEUtils::SharedObject<VariableDeclaration::Construction>(new VariableDeclaration::Construction());
            construction->BufferType=buffer;construction->ConstructorName=name;construction->StorageField=implementation->LiteralArrayField;
            if(field.Default&&field.Default->IsArray)construction->Initializer=field.Default;
            field.Construct=construction;field.HasDefault=false;field.Default.Reset();
        }
        // Refresh only the compilation view's type spelling; editor text remains original.
        field.TypeTokens=Tokenizer::Tokenize(Spelling(field.DeclaredType));field.ArrayShape.Clear();return true;
    }
    bool Process(IContainer& owner)
    {
        if(owner.TemplateParameters.Count() || owner.GetKind()==IContainer::ContainerKind::Blueprint)return true;
        if(!ExpandBlueprintMembers(owner))return false;
        if((owner.GetKind()==IContainer::ContainerKind::Struct||owner.GetKind()==IContainer::ContainerKind::Enum)&&!owner.IsCompilerDefault&&!owner.NativeLayout.NativeSymbol){auto type=FunctionLookup(_source,&owner).ResolveType(TypeInfo::FromName(DeclarationNames::Qualified(&_source,owner).CStr()));if(!ValueOperations(type,&owner))return false;}
        if(_blueprintIndex.Count() && (owner.GetKind()==IContainer::ContainerKind::Graph || owner.GetKind()==IContainer::ContainerKind::Library) && !PrepareMacroBlueprintReceiver(owner))return false;
        if(owner.GetKind()==IContainer::ContainerKind::Macro && MacroHasBlueprints(static_cast<const NodeDeclaration&>(owner)))return true;
        for(const auto& anchor:owner.Fields)
        {
            auto* field=static_cast<VariableDeclaration*>(anchor.Get());
            if(field->Type==VariableDeclaration::Kind::Parameter){if(!Concrete(field->DeclaredType,&owner))return false;continue;}
            if(!Field(*field,owner))return false;
        }
        for(size_t n=0;n<owner.Declarations.Count();++n)if(auto* child=dynamic_cast<IContainer*>(owner.Declarations[n].Get())){if(owner.IsClosedTemplateInstance)child->IsClosedTemplateInstance=true;if(!Process(*child))return false;}
        return true;
    }
    TemplateExpander(Source& source,Text& error):_source(source),_error(error){ReindexBlueprints();}
public:
    static bool Needed(const Source& source)
    {
        const auto visit=[&](auto&& self,const Source::Anchor& anchor)->bool
        {
            const auto* container=dynamic_cast<const IContainer*>(anchor.Get());if(!container)return false;
            if(container->GetKind()==IContainer::ContainerKind::Blueprint)return true;
            if((container->GetKind()==IContainer::ContainerKind::Struct||container->GetKind()==IContainer::ContainerKind::Enum)&&!container->IsCompilerDefault&&!container->NativeLayout.NativeSymbol&&!source.TemplatesExpanded)return true;
            if(container->TemplateParameters.Count())
            {for(const auto& section:container->Attributes)for(const auto& attribute:section.Attributes)if(attribute.Name.Equals(Text("ArrayStorage")))return true;return false;}
            for(const auto& field:container->Fields)
            {
                const auto* value=static_cast<const VariableDeclaration*>(field.Get());if(value->DeclaredType.Template)return true;
                if(value->DeclaredType.Format)for(const auto& node:value->DeclaredType.Format->Nodes)if(node.Type.Template)return true;
                for(const auto& section:value->Attributes)for(const auto& attribute:section.Attributes)if(attribute.Name.Equals(Text("UseTemplate")))return true;
            }
            for(const auto& child:container->Declarations)if(self(self,child))return true;return false;
        };
        for(const auto& anchor:source.Anchors)if(visit(visit,anchor))return true;return false;
    }
    static Result Expand(const Source& original)
    {
        Result result;result.SourceFile=VEUtils::SharedObject<Source>(new Source());result.SourceFile->Parshe(original.Generate());
        if(result.SourceFile->HasErrors()){result.Error=Text("Cannot parse the template compilation view.");return result;}
        for(size_t n=0;n<original.Anchors.Count()&&n<result.SourceFile->Anchors.Count();++n)Metadata(original.Anchors[n],result.SourceFile->Anchors[n]);
        result.SourceFile->BindGenerated=original.BindGenerated;result.SourceFile->GeneratedContext=original.GeneratedContext;
        TemplateExpander expander(*result.SourceFile,result.Error);
        for(size_t n=0;n<result.SourceFile->Anchors.Count();++n)if(auto* container=dynamic_cast<IContainer*>(result.SourceFile->Anchors[n].Get()))if(!expander.ExpandBlueprintMembers(*container))return result;
        if(!expander.NormalizeBlueprintAliases())return result;
        if(!expander.PrepareMacroBlueprints())return result;
        for(size_t n=0;n<result.SourceFile->Anchors.Count();++n)if(auto* container=dynamic_cast<IContainer*>(result.SourceFile->Anchors[n].Get())){
        if(!expander.Process(*container))return result;}

        const size_t count=result.SourceFile->Anchors.Count();
        for(size_t n=0;n<count;++n)if(auto* definition=dynamic_cast<IContainer*>(result.SourceFile->Anchors[n].Get()))if(definition->GetKind()!=IContainer::ContainerKind::Blueprint&&definition->TemplateParameters.Count()==1&&definition->TemplateParameters[0].IsType&&definition->TemplateParameters[0].Type.IsWildcard())
        {
            bool array=false;for(const auto& section:definition->Attributes)for(const auto& attribute:section.Attributes)if(attribute.Name.Equals(Text("ArrayStorage")))array=true;
            if(array){TemplateUse use;use.Name=DeclarationNames::Qualified(result.SourceFile.Get(),*definition);Text name;if(!expander.Instantiate(use,definition,name))return result;}
        }
        result.SourceFile->TemplatesExpanded=true;
        if(result.SourceFile->BindGenerated && !result.SourceFile->BindGenerated(result.SourceFile->GeneratedContext,*result.SourceFile,result.Error))return result;
        result.Success=true;result.Changed=true;return result;
    }
};

#include "CppGenerator.h"
#include "Lookup.h"
#include "../ASM/MemoryLayout.h"
#include "../Runtime/CompositeInitializer.h"
#include "../ASM/AssemblyIndex.h"
#include "../ASM/ControlFlow.h"
#include <stdio.h>
#include <string.h>
#ifdef VOIDSCRIPT_COMPILE_PROFILE
#include <time.h>
#define VS_CPP_PHASE(name) do {clock_t now=clock();fprintf(stderr,"CPP_PROFILE %s %.3f\n",name,double(now-phase)/CLOCKS_PER_SEC);phase=now;} while(0)
#else
#define VS_CPP_PHASE(name) ((void)0)
#endif

namespace
{
using Text=AssemblyProgram::Text;
using I=AssemblyInstruction;
using P=I::Paramiter;
using K=TypeInfo::Kind;
constexpr size_t None=static_cast<size_t>(-1);
Text Number(size_t n) { char value[32]; snprintf(value,sizeof(value),"%llu",static_cast<unsigned long long>(n)); return Text(value); }
// Preserve source identifiers. Encode punctuation for qualified names; native
// identifier collisions intentionally remain visible to the C++ compiler.
Text operator+(const Text& a,const Text& b){Text result=a;result.Append(b);return result;}
Text operator+(const Text& a,const char* b){Text result=a;result.Append(b);return result;}
Text operator+(const char* a,const Text& b){Text result(a);result.Append(b);return result;}
Text Name(const Text& source)
{
    Text result;
    for(size_t i=0;i<source.Length();++i)
    {
        unsigned char c=static_cast<unsigned char>(source[i]);
        if(VEUtils::IsLetterOrDigit(c)||c=='_') result.Append(reinterpret_cast<const char*>(&c),1);
        else { char escaped[5]; snprintf(escaped,sizeof(escaped),"_%02X",c); result.Append(escaped); }
    }
    return result;
}
bool Exec(const TypeInfo& t) { return t.Name.Equals(Text("exec")); }
bool Register(const Text& t,size_t& n)
{
    if(t.Length()<2 || t[0]!='r') return false;
    n=0; for(size_t i=1;i<t.Length();++i) { if(!VEUtils::IsDigit(t[i])) return false; n=n*10+size_t(t[i]-'0'); if(n>99) return false; }
    return true;
}
// VASM reads bool values as 0/1 i32. Native bool references use call-site bridges.
K Normalize(K t) { return t==K::CharByte ? K::UnsignedByte : t==K::CharShort ? K::UnsignedShort : t; }
uint32_t Mask(K t) { return t==K::Unresolved ? 1u : 1u<<static_cast<unsigned>(Normalize(t==K::Boolean?K::SignedInt:t)); }
K Single(uint32_t mask)
{
    if(!mask || (mask&(mask-1))) return K::Unresolved;
    for(unsigned i=1;i<32;++i) if(mask==(1u<<i)) return static_cast<K>(i);
    return K::Unresolved;
}
const char* ScalarName(K t)
{
    switch(t)
    {
    case K::Double:return "double";case K::Float:return "float";case K::SignedLong:return "int64_t";case K::UnsignedLong:return "uint64_t";
    case K::SignedInt:return "int32_t";case K::UnsignedInt:return "uint32_t";case K::SignedShort:return "int16_t";case K::UnsignedShort:case K::CharShort:return "uint16_t";
    case K::SignedByte:return "int8_t";case K::UnsignedByte:case K::CharByte:return "uint8_t";case K::Boolean:return "bool";case K::MemoryAddress:return "void*";default:return nullptr;
    }
}
bool Floating(K t) { return t==K::Float || t==K::Double; }
const char* Unsigned(K t)
{
    switch(Normalize(t)) { case K::SignedByte:case K::UnsignedByte:return "uint8_t";case K::SignedShort:case K::UnsignedShort:return "uint16_t";
    case K::SignedLong:case K::UnsignedLong:return "uint64_t";default:return "uint32_t"; }
}
Text Cast(const char* type,const Text& value) { Text s("static_cast<");s.Append(type);s.Append(">(");s.Append(value.CStr());s.Append(")");return s; }
Text Binary(const Text& a,const char* op,const Text& b) { Text s("(");s.Append(a.CStr());s.Append(op);s.Append(b.CStr());s.Append(")");return s; }
Text NativeName(const IContainer* container)
{
    if(container) for(const auto& section:container->Attributes) for(const auto& attr:section.Attributes)
        if(attr.Name.Equals(Text("NativeCppType"))) for(const auto& token:attr.Arguments)
            if(token.text.Length()>1 && token.text[0]=='"') return token.text.Substring(1,token.text.Length()-2);
    return {};
}
}
struct CppGenerator::Backend
{
    const NodeLowerer::Module& Module;
    const Source& Symbols;
    const CppGenerator::Options& Options;
    Text Error,Includes;
    bool NeedsCallbacks=false;bool NeedsGraphReferences=false,NeedsMemory=false,NeedsFormats=false,NeedsWildcard=false;
    Text FormatDefinitions,FactoryDeclarations,FactoryDefinitions,NativeGlobalInitializers;VEUtils::Array<Text> DefinedFormats,DefinedRecords,ActiveRecords;
    VEUtils::Array<unsigned char> Keep;
    VEUtils::Array<Text> Names,MemberNames,Headers;
    const VEUtils::Array<AssemblyProgram>& Programs;
    const AssemblyProgram* Current=nullptr;
    bool EmitInstanceBody=false;
    VEUtils::Array<Text> GraphMemberBodies;
    size_t PC=0,NativeEntryPC=0;
    const AssemblyLabelIndex* LabelNames=nullptr;
    struct State { uint32_t Types[100]={}; bool Reachable=false; };
    VEUtils::Array<State> States;
    VEUtils::Array<size_t> OperandOffsets;
    bool Used[100][32]={};
    Backend(const NodeLowerer::Module& module,const Source& symbols,const CppGenerator::Options& options):Module(module),Symbols(module.Symbols(symbols)),Options(options),Programs(module.Functions) {}
    bool Fail(const char* message)
    {
        if(!Error.Length()) { Error=Text("C++ generation: "); if(Current) { Error.Append(Current->Owner.CStr());Error.Append(".");Error.Append(Current->Name.CStr());Error.Append(" at instruction ");Error.Append(Number(PC+1).CStr());Error.Append(": "); } Error.Append(message); if(Current&&PC<Current->Code.Count()){Error.Append(" [");auto instruction=Current->Code[PC];Error.Append(instruction.Generate());Error.Append("]");} }
        return false;
    }
    const NodeLowerer::Data* Container(const Text& name) const { for(const auto& d:Module.Containers) if(d.Name.Equals(name)) return &d;return nullptr; }
    TypeInfo Resolve(const TypeInfo& t) const { return FunctionLookup(Symbols,Current ? Current->Declaration : nullptr).ResolveType(t); }
    K RegisterKind(const TypeInfo& t) const
    {
        if(t.Type==K::Enum){MemoryLayout::Info layout;if(MemoryLayout::Get(t,&Symbols,Current?Current->Declaration:nullptr,layout))return layout.Primitive.Type;}
        return t.Type;
    }
#include "CppTemplates.inc"
    Text Type(const TypeInfo& source)
    {
        const auto t=Resolve(source);
        if(t.Format)
        {
            Text error;if(!t.Format->ValidateNaming(error))return Fail(error.CStr()),Text();
            NeedsFormats=true;const auto& tree=*t.Format;const auto& node=tree.Nodes[tree.Root];
            if(node.Form==TypeFormat::Kind::Array)
            {
                size_t count=0;if(!tree.FixedCount(tree.Root,count))return Fail("Resolve array extents before native generation."),Text();
                Text result("VoidScriptRuntime::FormatArray<");result.Append(Type(tree.SubType(node.Element)));result.Append(",");result.Append(Number(count));result.Append(">");return result;
            }
            const Text name=Name(node.Type.Name);if(NamingTypes)return name;
            for(const auto& known:DefinedFormats)if(known.Equals(node.Key))return name;
            // Resolve child definitions first, so generated group definitions are
            // dependency ordered and never depend on their source placement.
            Text definition("struct ");definition.Append(name);definition.Append("\n{\n");
            for(const auto& member:node.Members)
            {
                definition.Append("    ");definition.Append(QualifiedType(tree.SubType(member.Type),tree.Nodes[member.Type].ReadOnly));definition.Append(" ");
                if(member.HasName)definition.Append(Name(member.Name));else{definition.Append("vs_member_");definition.Append(Number(member.Ordinal));}definition.Append(";\n");
            }
            definition.Append("    bool operator==(const ");definition.Append(name);definition.Append("& other) const {return true");
            for(const auto& member:node.Members){definition.Append(" && VoidScriptRuntime::ValueEquals(");definition.Append(Name(member.Name));definition.Append(",other.");definition.Append(Name(member.Name));definition.Append(",0)");}
            definition.Append(";}\n};\n\n");FormatDefinitions.Append(definition);DefinedFormats.Add(node.Key);return name;
        }
        if(t.IsWildcard()){NeedsWildcard=true;return Text("VoidScriptRuntime::WildcardValue");}
        if(t.Type==K::Event)return Text("void*"); // Revocable callback handle, matching the runtime layout.
        if(t.IsArray())
        {
            MemoryRange range;Text raw=t.Name;raw.Append(t.ArrayShape.CStr());
            if(!MemoryRange::Parse(raw,range)||range.ExplicitStart||range.End.IsRegister){Fail("Unresolved array storage type: ");Error.Append(raw);return Text();}
            TypeInfo element=t;element.ArrayShape.Clear();Text result("vs_array<");result.Append(Type(element).CStr());result.Append(",");result.Append(Number(static_cast<size_t>(range.End.Value)).CStr());result.Append(">");return result;
        }
        if(const auto* name=ScalarName(t.Type)) return Text(name);
        if(t.Type==K::Enum && !t.NativeSymbol){MemoryLayout::Info layout;if(MemoryLayout::Get(t,&Symbols,nullptr,layout) && layout.Primitive.IsBuiltin())return Type(layout.Primitive);}
        if(const auto* d=Container(t.Name))
        {
            const auto native=NativeName(d->Declaration);if(native.Length())
            {
                for(const auto& section:d->Declaration->Attributes)for(const auto& attr:section.Attributes)if(attr.Name.Equals(Text("NativeCppHeader")))for(const auto& token:attr.Arguments)if(token.text.Length()>1&&token.text[0]=='"')
                {Text header("#include ");header.Append(token.text);header.Append("\n");bool known=false;for(const auto& h:Headers)if(h.Equals(header))known=true;if(!known)Headers.Add(header);}
                return native;
            }
            if(d->Kind==IContainer::ContainerKind::Graph) {NeedsGraphReferences=true;return RecordName(d->Name);}
            if(d->Kind==IContainer::ContainerKind::Struct) {if(!NamingTypes&&!RecordDefinition(*d))return {};return RecordName(d->Name);}
        }
        Text detail("Unsupported C++ value type: ");detail.Append(t.Name);detail.Append(" (kind ");detail.Append(Number(static_cast<size_t>(t.Type)));detail.Append(")");Fail(detail.CStr());return {};
    }
    Text QualifiedType(const TypeInfo& type,bool readOnly)
    {
        Text result=Type(type);
        if (!readOnly) return result;
        if (Resolve(type).Type==K::MemoryAddress) { result.Append(" const"); return result; }
        Text qualified("const "); qualified.Append(result.CStr()); return qualified;
    }
    size_t FindCall(const AssemblyProgram& caller,const Text& symbol) const
    {
        const NodeDeclaration* resolved=nullptr;
        for(const auto& op:caller.Code)if(op.Kind==I::Call && op.Paramiters.Count() && op.Paramiters[0].ParamiterText.Equals(symbol) && op.Paramiters[0].CallableDeclaration){resolved=op.Paramiters[0].CallableDeclaration;break;}
        if(resolved)for(size_t n=0;n<Module.Functions.Count();++n)if(Module.Functions[n].Declaration==resolved)return n;
        const AssemblyProgram::Callee* callee=nullptr;
        for(const auto& c:caller.Callees) if(c.Symbol.Equals(symbol)) { callee=&c;break; }
        for(size_t i=0;i<Module.Functions.Count();++i)
        {
            const auto& f=Module.Functions[i];
            if(callee && callee->Declaration==f.Declaration && callee->Owner.Equals(f.Owner)) return i;
            if(!callee) { Text full=f.Owner; if(full.Length()) full.Append("."); full.Append(f.Name.CStr()); if(symbol.Equals(full)) return i; }
        }
        return None;
    }
    bool HasExports() const { for(const auto& f:Module.Functions)if(f.IsExported)return true; return false; }
    bool LibraryMode() const { return Module.ProgramEntryOwner.IsEmpty() && !Options.Roots.Count(); }
    bool Select()
    {
        Keep.Resize(Module.Functions.Count());Names.Resize(Module.Functions.Count());MemberNames.Resize(Module.Functions.Count());
        for(size_t i=0;i<Keep.Count();++i)
        {
            const auto& f=Module.Functions[i];Text id=f.Owner;if(id.Length())id.Append(".");id.Append(f.Name.CStr());
            Names[i]=Name(id);
            if(f.ReceiverType.Length())
            {
                const auto* owner=Container(f.Owner);MemberNames[i]=owner&&GenericArray(*owner)&&GraphConstructor(f)?Text("Make"):Name(f.Name);
                Names[i]=RecordName(f.Owner);Names[i].Append("::");Names[i].Append(MemberNames[i]);
            }
            if(f.CompilerValueOperation)Names[i]=ValueName(f);
            const auto* owner=Container(f.Owner);if(owner&&owner->Declaration&&owner->Declaration->RuntimeTemplateFallback){Keep[i]=!f.IsExternal;continue;}
            if(f.IsExported) { Keep[i]=1; continue; }
            if(Module.ProgramEntryOwner.Length() && f.Owner.Equals(Module.ProgramEntryOwner) && f.Name.Equals(Text("main"))) { Keep[i]=1; continue; }
            if(!Options.FullyOptimize || (LibraryMode() && !HasExports())) Keep[i]=!f.IsExternal;
            else if(!f.IsExternal)
            {
                if(Options.Roots.Count()) { for(const auto& root:Options.Roots) if(id.Equals(root)||(f.Name.Equals(root)&&f.Owner.Equals(Module.ProgramEntryOwner.Length()?Module.ProgramEntryOwner:Options.Graph))) Keep[i]=1; }

            }
        }
        bool changed=true;
        while(changed)
        {
            changed=false;
            // Compiler-buffer construction is a typed dependency, not an ISA call.
            const auto construct=[&](const TypeInfo& type,const VariableDeclaration* declaration)
            {if(!declaration || !declaration->Construct)return;for(size_t n=0;n<Keep.Count();++n)if(!Keep[n] && Module.Functions[n].Owner.Equals(type.Name) && Module.Functions[n].Name.Equals(declaration->Construct->ConstructorName)){Keep[n]=1;changed=true;}};
            for(const auto& record:Module.Containers)for(const auto& field:record.Fields)construct(field.Type,field.Declaration);
            for(size_t n=0;n<Keep.Count();++n)if(Keep[n])for(const auto& slot:Module.Functions[n].Slots)construct(slot.Type,slot.Declaration);
            // Typed value-copy helpers depend on user Copy for contained graphs.
            const auto copies=[&](auto&& self,const TypeInfo& input,size_t depth)->void
            {
                if(depth>64)return;const auto type=Resolve(input);
                if(type.Format){const auto& tree=*type.Format;const auto& root=tree.Nodes[tree.Root];if(root.Form==TypeFormat::Kind::Array)self(self,tree.SubType(root.Element),depth+1);else if(root.Form==TypeFormat::Kind::Group)for(const auto& member:root.Members)self(self,tree.SubType(member.Type),depth+1);return;}
                if(type.Type==K::Graph)for(size_t n=0;n<Keep.Count();++n)if(!Keep[n]&&Programs[n].Owner.Equals(type.Name)&&Programs[n].Name.Equals(Text("Copy"))){Keep[n]=1;changed=true;}
                if(type.Type==K::Struct)if(const auto* data=Container(type.Name))for(const auto& field:data->Fields)self(self,field.Type,depth+1);
            };
            for(size_t n=0;n<Keep.Count();++n)if(Keep[n]&&Programs[n].CompilerValueOperation==unsigned(IContainer::ValueOperation::Copy))copies(copies,Programs[n].CompilerValueType,0);
            // Value parameters use the same user Copy constructor as owning C++ handles.
            for(size_t i=0;i<Keep.Count();++i)if(Keep[i])for(const auto& parameter:Programs[i].Parameters)if(!parameter.IsOutput&&!parameter.IsReference&&Resolve(parameter.Type).Type==K::Graph&&!parameter.Type.IsArray())
                for(size_t n=0;n<Keep.Count();++n)if(!Keep[n]&&Programs[n].Owner.Equals(Resolve(parameter.Type).Name)&&Programs[n].Name.Equals(Text("Copy"))){Keep[n]=1;changed=true;}
            // Owning references may run the user destructor without a source call.
            for(size_t i=0;i<Keep.Count();++i)if(Keep[i]&&Module.Functions[i].ReceiverType.Length())
                for(size_t j=0;j<Keep.Count();++j)if(!Keep[j]&&Module.Functions[j].Owner.Equals(Module.Functions[i].Owner)&&Module.Functions[j].Name.Equals(Text("Destroy"))&&!Module.Functions[j].Parameters.Count()){Keep[j]=1;changed=true;}
            for(size_t i=0;i<Keep.Count();++i)if(Keep[i])for(const auto& callback:Programs[i].Callbacks)for(size_t n=0;n<Programs.Count();++n)if(!Keep[n]&&Programs[n].Declaration==callback.Declaration){Keep[n]=1;changed=true;}
            for(size_t i=0;i<Keep.Count();++i) if(Keep[i]) for(const auto& op:Module.Functions[i].Code) if(op.Kind==I::Call)
            {
                const auto called=FindCall(Module.Functions[i],op.Paramiters[0].ParamiterText);
                if(called!=None && !Module.Functions[called].IsExternal && !Keep[called]) {Keep[called]=1;changed=true;}
            }
        }
        size_t count=0;for(auto k:Keep) count+=k!=0;
        return count || LibraryMode() || Fail("No runtime roots were found; specify graph entry nodes for full optimization.");
    }
    static Text GraphData(const Text& value){Text result("vs_graph_get(");result.Append(value);result.Append(")");return result;}
    bool LiteralBaseStorage(const NodeLowerer::Data& owner,const AssemblyProgram::Field& field)const
    {
        if(owner.Declaration&&owner.Declaration->CompilerLiteralExtension.IsArray()&&field.Name.Equals(Text("base")))return true;
        if(owner.Declaration)for(const auto& child:owner.Declaration->Declarations)if(const auto* node=dynamic_cast<const IContainer*>(child.Get()))
            if(!node->LiteralBaseField.IsEmpty()&&node->LiteralBaseField.Equals(field.Declaration?field.Declaration->Name:field.Name))return true;
        return false;
    }
    Text LiteralBaseInitialization(const AssemblyProgram& function)
    {
        if(!function.Declaration||function.Declaration->LiteralBaseField.IsEmpty()||!function.Parameters.Count()||!function.Parameters[0].Type.IsArray())return {};
        const auto& input=function.Parameters[0];Text data=ParameterName(input),count;
        if(input.Type.Format){count=data;count.Append(".Count");data.Append(".Data");}
        else{MemoryRange range;Text shape=input.Type.Name;shape.Append(input.Type.ArrayShape);if(!MemoryRange::Parse(shape,range)){Fail("Invalid blueprint literal buffer shape.");return {};}count=Number(size_t(range.End.Value));}
        Text destination;
        if(function.ReceiverType.Length()){destination=GraphData(EmitInstanceBody?Text("(*this)"):Text("self"));destination.Append("->");destination.Append(Name(function.Declaration->LiteralBaseField));}
        else destination=Name(AssemblyProgram::GlobalName(function.Owner,function.Declaration->LiteralBaseField));
        Text code("    if(!");code.Append(destination);code.Append(".Initialize(");code.Append(count);code.Append(",");code.Append(data);code.Append(",");code.Append(count);code.Append("))abort();\n");return code;
    }
    Text GraphDestroy(const Text& owner)
    {for(size_t n=0;n<Programs.Count();++n)if(Keep[n]&&Programs[n].Owner.Equals(owner)&&Programs[n].Name.Equals(Text("Destroy"))&&!Programs[n].Parameters.Count()){Text callback=RecordName(owner);callback.Append("::__ve_release");return callback;}return Text("nullptr");}
    Text GraphPrepare(const Text& value,const Text& owner)
    {Text data=RecordName(owner);Text result("vs_graph_storage.Prepare(");result.Append(value);result.Append(".__Object");result.Append(",vs_graph_type<");result.Append(data);result.Append(">(),");result.Append(GraphDestroy(owner));result.Append(")");return result;}
    bool GraphConstructor(const AssemblyProgram& function)const
    {if(!function.ReceiverType.Length())return false;if(NativeConstructor(function) || function.Name.Equals(Text("Make")) || (function.Declaration&&function.Declaration->CompilerArrayConstructor))return true;for(const auto& record:Module.Containers)for(const auto& field:record.Fields)if(field.Declaration&&field.Declaration->Construct&&field.Type.Name.Equals(function.Owner)&&field.Declaration->Construct->ConstructorName.Equals(function.Name))return true;for(const auto& body:Programs)for(const auto& slot:body.Slots)if(slot.Declaration&&slot.Declaration->Construct&&slot.Type.Name.Equals(function.Owner)&&slot.Declaration->Construct->ConstructorName.Equals(function.Name))return true;return false;}
    bool GraphLifecycle(const AssemblyProgram& function)const{return GraphConstructor(function)||(function.ReceiverType.Length()&&function.Name.Equals(Text("Destroy"))&&!function.Parameters.Count());}
    bool Marked(const AssemblyProgram& function,const char* name)const
    {if(function.Declaration)for(const auto& section:function.Declaration->Attributes)for(const auto& attr:section.Attributes)if(attr.Name.Equals(Text(name)))return true;return false;}
    bool NativeConstructors(const Text& owner)const
    {for(const auto& function:Programs)if(function.Owner.Equals(owner)&&NativeConstructor(function))return true;return false;}
    Text DirectNativeBase(const NodeLowerer::Data& d)const
    {for(const auto& base:d.Bases){const auto type=FunctionLookup(Symbols,d.Declaration).ResolveType(base);const auto* parent=Container(type.Name);if(parent){const auto name=NativeName(parent->Declaration);if(name.Length())return name;}}return {};}
    bool NativeConstructor(const AssemblyProgram& function)const
    {if(Marked(function,"NativeCppCopyConstructor"))return true;if(function.Declaration)for(const auto& section:function.Declaration->Attributes)for(const auto& attr:section.Attributes)if(attr.Name.Equals(Text("NativeCppConstructor")))return true;return false;}
    bool NativeBase(const Text& owner,const char* native,size_t depth=0)const
    {
        if(depth>64)return false;const auto* record=Container(owner);if(!record)return false;
        if(NativeName(record->Declaration).Equals(Text(native)))return true;
        if(record->Declaration)for(const auto& base:record->Declaration->NativeBases)if(base.Equals(Text(native)))return true;
        for(const auto& base:record->Bases){const auto type=FunctionLookup(Symbols,record->Declaration).ResolveType(base);if(NativeBase(type.Name,native,depth+1))return true;}return false;
    }
    Text ReceiverFields()const{return Text(EmitInstanceBody?"vs_graph_get(*this)->":"vs_graph_get(self)->");}
    Text ReceiverObject()const{return Text(EmitInstanceBody?"(*this)":"self");}
    Text ParameterName(const AssemblyProgram::Parameter& p) const { Text n(p.IsOutput ? "out_" : "in_");n.Append(Name(p.Name).CStr());return n; }
    Text Signature(size_t index,bool memberDeclaration=false,bool sourceBody=false)
    {
        const auto& f=Programs[index];Text out;
        if(f.ReceiverType.Length())
        {
            if(memberDeclaration){const auto* owner=Container(f.Owner);if(f.IsExported&&(!owner||!owner->IsExported))out.Append("VS_EXPORT ");}
            else if(Options.FullyOptimize&&(!LibraryMode()||HasExports()))out.Append("inline ");
            out.Append("void ");if(sourceBody){out.Append("__ve_");out.Append(MemberNames[index]);out.Append("_body");}else out.Append(memberDeclaration?MemberNames[index]:Names[index]);
        }
        else{out.Append(f.IsExported ? "VS_EXPORT void " : Options.FullyOptimize && (!LibraryMode() || HasExports()) ? "inline void " : "void ");out.Append(Names[index]);}
        out.Append("(");bool comma=false;
        for(const auto& p:f.Parameters)
        {
            if(!p.IsOutput&&!p.IsReference&&Resolve(p.Type).Type==K::Graph&&!p.Type.IsArray()){bool copy=false;const auto owner=Resolve(p.Type).Name;for(size_t n=0;n<Programs.Count();++n)if(Keep[n]&&Programs[n].Owner.Equals(owner)&&Programs[n].Name.Equals(Text("Copy"))&&Programs[n].Parameters.Count()==1&&Programs[n].Parameters[0].IsReference&&Programs[n].Parameters[0].IsReadOnly)copy=true;if(!copy){Fail("Graph value input requires user-defined Copy(in const Graph& source).");return {};}}
            if(p.IsOutput && p.IsReference){Fail("Reference-return aliases require explicit C++ alias storage lowering.");return {};}
            if(Exec(p.Type) && !p.IsOutput) continue;
            if(comma)out.Append(", ");comma=true;
            if(Exec(p.Type)) {out.Append("void (*");out.Append(ParameterName(p).CStr());out.Append(")()");continue;}
            out.Append(QualifiedType(p.Type,p.IsReadOnly).CStr());
            if(p.IsReference || p.IsOutput)out.Append("&");out.Append(" ");out.Append(ParameterName(p).CStr());
        }
        out.Append(")");return out;
    }
    TypeInfo StorageType(const P& p) const
    {
        if(!Current)return Resolve(p.DefincionType);
        for(const auto& param:Current->Parameters) if(p.ParamiterText.Equals(param.Name))return Resolve(param.Type);
        for(const auto& slot:Current->Slots) if(p.ParamiterText.Equals(slot.Name))return Resolve(slot.Type);
        return Resolve(p.DefincionType);
    }
    uint32_t ValueType(const P& p,const State& state) const
    {
        size_t reg;if(Register(p.ParamiterText,reg))return state.Types[reg];
        return Mask(RegisterKind(StorageType(p)));
    }
    const AssemblyProgram::Callee* Callee(const Text& name) const {for(const auto& c:Current->Callees)if(c.Symbol.Equals(name))return &c;return nullptr;}
    const NodeDeclaration* CallDeclaration(const I& op) const
    {if(const auto* c=Callee(op.Paramiters[0].ParamiterText))return c->Declaration;return op.Paramiters[0].CallableDeclaration;}
    K Destination(const I& op,size_t index) const
    {
        auto t=StorageType(op.Paramiters[index]);if(ScalarName(t.Type))return Normalize(t.Type);
        // Cast destinations are annotated by the defining ASM's output storage.
        if(index<op.Paramiters.Count())for(size_t i=PC+1;i<Current->Code.Count();++i)
        {
            const auto& use=Current->Code[i];
            if(use.Kind==I::Store && use.Paramiters[0].ParamiterText.Equals(op.Paramiters[index].ParamiterText))return Normalize(StorageType(use.Paramiters[1]).Type);
        }
        return K::Unresolved;
    }
    State Transfer(const I& op,State state) const
    {
        size_t destination=None;uint32_t type=1;
        switch(op.Kind)
        {
        case I::Move:destination=0;type=ValueType(op.Paramiters[1],state);break;
        case I::Load:destination=0;{const auto t=StorageType(op.Paramiters[1]);type=Mask(t.IsArray() || t.Type==K::Struct ? K::MemoryAddress : RegisterKind(t));}break;
        case I::New:destination=0;type=Mask(K::MemoryAddress);break;
        case I::Cast:case I::ReinterpretCast:return state;
        case I::Select:destination=1;type=ValueType(op.Paramiters[2],state);break;
        case I::Call:
            if(const auto* decl=CallDeclaration(op))
            {
                const auto* binding=Callee(op.Paramiters[0].ParamiterText);const size_t called=FindCall(*Current,op.Paramiters[0].ParamiterText);const size_t first=(binding&&binding->HasReceiver)||(!binding&&called!=None&&Module.Functions[called].ReceiverType.Length())?2:1;
                for(size_t i=first;i<op.Paramiters.Count() && i-first<decl->Pins.Count();++i)
                {const auto* p=decl->GetPin(i-first);size_t reg;if((p->Flow==VariableDeclaration::Direction::Out || (p->IsReference && !p->IsConst)) && Register(op.Paramiters[i].ParamiterText,reg))state.Types[reg]=Mask(RegisterKind(Resolve(p->DeclaredType)));}
            }
            return state;
        case I::Label:case I::Store:case I::Return:case I::Jump:case I::Link:case I::Yield:case I::Trap:case I::DebugBreak:return state;
        case I::Copy:case I::Fill:case I::Free:return state;
        default:destination=0;type=ValueType(op.Paramiters[1],state);if(op.Kind>=I::Equal && op.Kind<=I::LessThanEqual)type=Mask(K::SignedInt);break;
        }
        size_t reg;if(destination<op.Paramiters.Count() && Register(op.Paramiters[destination].ParamiterText,reg))state.Types[reg]=type;
        return state;
    }
    size_t Label(const Text& target) const {return LabelNames ? LabelNames->Find(target) : None;}
    bool Analyze()
    {
        States.Clear();States.Resize(Current->Code.Count());memset(Used,0,sizeof(Used));
        if(!States.Count())return Fail("Function has no instruction body.");
        NativeEntryPC=0;
        if(!Current->HasImplicitEntry&&Current->Entries.Count())
        {
            if(Current->Entries.Count()!=1)return Fail("Multiple explicit exec entries require per-entry native lowering; refusing to choose the first label.");
            NativeEntryPC=Label(Current->Entries[0]);if(NativeEntryPC==None)return Fail("Declared exec entry label is missing.");
        }
        States[NativeEntryPC].Reachable=true;for(auto& t:States[NativeEntryPC].Types)t=1;
        VEUtils::Array<size_t> work;work.Add(NativeEntryPC);
        for(size_t cursor=0;cursor<work.Count();++cursor)
        {
            const size_t i=work[cursor];PC=i;const auto& op=Current->Code[i];const auto state=Transfer(op,States[i]);
            size_t edges[2]={i+1,None};
            if(op.Kind==I::Return || op.Kind==I::Trap)edges[0]=None;
            if(op.Kind==I::Jump) {edges[0]=Label(op.Paramiters[op.Paramiters.Count()-1].ParamiterText);if(op.Paramiters.Count()==2)edges[1]=i+1;}
            for(auto next:edges)if(next<States.Count())
            {
                bool changed=!States[next].Reachable;
                if(!States[next].Reachable)States[next]=state;
                else for(size_t r=0;r<100;++r){const auto value=States[next].Types[r]|state.Types[r];if(value!=States[next].Types[r]){States[next].Types[r]=value;changed=true;}}
                if(changed)work.Add(next);
            }
        }
        return true;
    }
    Text Reg(size_t reg,K type)
    {
        type=Normalize(type==K::Boolean?K::SignedInt:type);if(!ScalarName(type)){Fail("Register type is uninitialized, ambiguous at a branch merge, or unsupported.");return {};}
        Used[reg][static_cast<size_t>(type)]=true;Text n("r");n.Append(Number(reg).CStr());n.Append("_");n.Append(type==K::MemoryAddress ? "address" : ScalarName(type));return n;
    }
    Text Literal(const P& p)
    {
        Text text=p.ParamiterText;
        uint64_t enumBits;if(AssemblyValidator::TryEnumValue(p,enumBits)){char raw[48];snprintf(raw,sizeof(raw),"UINT64_C(%llu)",static_cast<unsigned long long>(enumBits));return Cast(Type(p.DefincionType).CStr(),Text(raw));}
        if(text.Equals(Text("null")))return Text("nullptr");
        if(text.Equals(Text("true")))return Text("1");if(text.Equals(Text("false")))return Text("0");
        if(text.Length() && (text[0]=='\'' || text[0]=='"'))return text;
        // Lexically remove only the language's explicit numeric type suffix.
        const char* suffixes[]={"sb","us","ul","b","s","i","u","l","f","d","h"};
        for(auto suffix:suffixes){const size_t n=strlen(suffix);if(text.Length()>n && text.Substring(text.Length()-n,n).Equals(Text(suffix)))
            {if((suffix[0]=='f' || suffix[0]=='d' || suffix[0]=='b') && text.Length()>2 && text[0]=='0' && (text[1]=='x' || text[1]=='X'))continue;text=text.Substring(0,text.Length()-n);break;}}
        const auto t=StorageType(p);if(t.Type==K::MemoryAddress){Fail("MemoryAddress literals must use null; integers require an explicit ReinterpretCast.");return {};}if(t.Type==K::Enum)return Cast(Type(t).CStr(),text);if(const char* cpp=ScalarName(t.Type))return Cast(cpp,text);
        Fail("Unsupported constant literal type: ");Error.Append(t.Name);Error.Append(" value ");Error.Append(p.ParamiterText);return {};
    }
    Text CallbackOperand(const AssemblyProgram::Callback& callback)
    {
        size_t target=None;for(size_t n=0;n<Programs.Count();++n)if(Programs[n].Declaration==callback.Declaration){target=n;break;}
        if(target==None){Fail("Callback target was not retained.");return {};}
        NeedsCallbacks=true;const auto& function=Programs[target];Text result("vs_callbacks.Add(");
        if(callback.Receiver.Length())
        {
            if(!callback.Receiver.Equals(Text("this"))||!Current->ReceiverType.Length()){Fail("Compiled callbacks require their declared graph receiver.");return {};}
            NeedsGraphReferences=true;const Text receiver=ReceiverObject();result.Append(receiver);result.Append(".__Object,[raw=");result.Append(receiver);result.Append(".__Object](void* const* arguments,size_t count)->bool{if(count!=");result.Append(Number(function.Parameters.Count()));result.Append(")return false;vs_callback_view<");result.Append(RecordName(function.Owner));result.Append("> view(raw);view.Value.");result.Append(MemberNames[target]);
        }
        else{result.Append("[](void* const* arguments,size_t count)->bool{if(count!=");result.Append(Number(function.Parameters.Count()));result.Append(")return false;");result.Append(Names[target]);}
        result.Append("(");
        for(size_t n=0;n<function.Parameters.Count();++n){if(n)result.Append(",");result.Append("*static_cast<");result.Append(Type(function.Parameters[n].Type));result.Append("*>(arguments[");result.Append(Number(n));result.Append("])");}
        result.Append(");return true;})");return result;
    }    Text Operand(const P& p,const State& state,bool output=false,K written=K::Unresolved)
    {
        for(const auto& callback:Current->Callbacks)if(callback.Symbol.Equals(p.ParamiterText))return CallbackOperand(callback);
        if(p.IsIndirect)
        {
            NeedsMemory=true;const auto type=Type(p.DefincionType);
            if(Single(state.Types[p.Range.End.Register])!=K::MemoryAddress){Fail("Typed storage requires a MemoryAddress register.");return {};}
            Text value("*static_cast<");value.Append(type);value.Append("*>(vs_memory_span(");value.Append(Reg(p.Range.End.Register,K::MemoryAddress));value.Append(",0,sizeof(");value.Append(type);value.Append(")))");return value;
        }

        if(p.IsAddress)
        {
            P base=p;base.ParamiterText=p.AddressSource;base.IsAddress=false;base.Operand=I::OperandKind::Variable;base.DefincionType=p.AddressType;
            Text value("const_cast<void*>(static_cast<const void*>(&(");value.Append(Operand(base,state).CStr());value.Append(")))");return value;
        }
        size_t reg;if(Register(p.ParamiterText,reg))return Reg(reg,output ? written : Single(ValueType(p,state)));
        if(p.ParamiterText.Equals(Text("_"))){Fail("Discarded calls need an explicitly typed output; unsupported in this backend yet.");return {};}
        if(p.Operand==I::OperandKind::Value || I::ClassifySyntax(p.ParamiterText)==I::SyntaxKind::Literal)return Literal(p);
        if(Current->ReceiverType.Length()&&p.ParamiterText.Equals(Text("this")))return ReceiverObject();
        for(const auto& param:Current->Parameters)if(p.ParamiterText.Equals(param.Name))return ParameterName(param);
        const auto graphQuery=[&](const Text& root,const TypeInfo& type,const Text& value,Text& query)->bool
        {if(type.Type!=K::Graph||type.IsArray()||type.Format)return false;Text prefix=root;prefix.Append(".");if(p.ParamiterText.Length()<=prefix.Length()||!p.ParamiterText.Substring(0,prefix.Length()).Equals(prefix))return false;const auto member=p.ParamiterText.Substring(prefix.Length());if(!member.Equals(Text("RefCount"))&&!member.Equals(Text("IsValid")))return false;query=Text(member.Equals(Text("RefCount"))?"VoidScriptRuntime::GraphObjectStorage::Count(":"VoidScriptRuntime::GraphObjectStorage::Valid(");query.Append(value);query.Append(".__Object)");return true;};
        Text query;
        if(Current->ReceiverType.Length()){TypeInfo receiver=TypeInfo::FromName(Current->Owner.CStr());receiver.Type=K::Graph;if(graphQuery(Text("this"),receiver,ReceiverObject(),query))return query;}
        for(const auto& param:Current->Parameters)if(graphQuery(param.Name,Resolve(param.Type),ParameterName(param),query))return query;
        for(const auto& field:Current->Fields){Text root=field.IsGlobal?field.Name:Text("this.");if(!field.IsGlobal)root.Append(field.Name);Text expression=field.IsGlobal?Name(field.Name):ReceiverFields();if(!field.IsGlobal)expression.Append(Name(field.Name));if(graphQuery(root,Resolve(field.Type),expression,query))return query;}
        const auto slotExpression=[&](const AssemblyProgram::Slot& slot)->Text
        {
            if(slot.IsInput||slot.IsOutput)for(const auto& parameter:Current->Parameters)
                if(parameter.Name.Equals(slot.SourceName))return ParameterName(parameter);
            Text value=Name(slot.Name);if(slot.Type.NativeSymbol && slot.Type.Type!=K::Enum)value.Append(".Get()");return value;
        };
        const auto compositeMember=[&](const Text& root,const TypeInfo& rootType,const Text& expression,Text& result)->bool
        {
            TypeInfo rootBacking;Text rootField;
            if((!rootType.Format&&rootType.Type!=K::Struct&&rootType.Type!=K::Graph&&!rootType.IsArray()&&!MemoryLayout::GraphArray(rootType,&Symbols,Current->Declaration,rootBacking,rootField)) || p.ParamiterText.Length()<=root.Length() || (p.ParamiterText[root.Length()]!='.' && p.ParamiterText[root.Length()]!='[') || !p.ParamiterText.Substring(0,root.Length()).Equals(root))return false;
            TypeInfo type=rootType;result=expression;size_t at=root.Length();
            while(at<p.ParamiterText.Length())
            {
                if(p.ParamiterText[at]=='[')
                {
                    size_t end=at+1;while(end<p.ParamiterText.Length() && p.ParamiterText[end]!=']')++end;
                    TypeInfo backing;Text field;
                    Text countField;
                    if(MemoryLayout::GraphArray(type,&Symbols,Current->Declaration,backing,field,&countField))
                    {
                        if(end==p.ParamiterText.Length())return false;const auto& tree=*backing.Format;auto element=tree.SubType(tree.Nodes[tree.Root].Element);
                        P index;index.ParamiterText=p.ParamiterText.Substring(at+1,end-at-1);index.DefincionType=TypeInfo::FromName("ulong");
                        const auto receiver=GraphData(result);Text access("static_cast<");access.Append(Type(element));access.Append("*>(");access.Append(receiver);access.Append("->");access.Append(Name(field));access.Append(")[vs_checked_index(");access.Append(Operand(index,state));access.Append(",");access.Append(receiver);access.Append("->");access.Append(Name(countField));access.Append(")]");result=access;type=element;at=end+1;continue;
                    }
                    if(end==p.ParamiterText.Length() || !type.IsArray())return false;
                    P index;index.ParamiterText=p.ParamiterText.Substring(at+1,end-at-1);index.DefincionType=TypeInfo::FromName("ulong");
                    if(type.Format)
                    {
                        const auto& tree=*type.Format;const auto& shape=tree.Nodes[tree.Root];if(shape.Form!=TypeFormat::Kind::Array)return false;
                        result.Append("[");result.Append(Operand(index,state));result.Append("]");type=tree.SubType(shape.Element);
                    }
                    else
                    {
                        MemoryRange range;Text raw=type.Name;raw.Append(type.ArrayShape);if(!MemoryRange::Parse(raw,range)||range.End.IsRegister)return false;
                        result.Append("[vs_checked_index(");result.Append(Operand(index,state));result.Append(",");result.Append(Number(size_t(range.End.Value)));result.Append(")]");type.ArrayShape.Clear();
                    }
                    at=end+1;continue;
                }
                if(p.ParamiterText[at]!='.')return false;++at;
                size_t end=at;while(end<p.ParamiterText.Length() && p.ParamiterText[end]!='.' && p.ParamiterText[end]!='[')++end;
                const auto member=p.ParamiterText.Substring(at,end-at);TypeInfo next;size_t offset=0;
                TypeInfo backing;Text backingField;
                if((member.Equals(Text("Count"))||member.Equals(Text("Data"))) && MemoryLayout::GraphArray(type,&Symbols,Current->Declaration,backing,backingField))
                {
                    const auto* record=Container(type.Name);result=GraphData(result);result.Append("->");result.Append(Name(member.Equals(Text("Data"))?backingField:record->Declaration->ArrayCountField));type=TypeInfo::FromName(member.Equals(Text("Data"))?"MemoryAddress":"ulong");at=end;continue;
                }
                if(type.IsWildcard() && member.Equals(Text("IsValid"))){result.Append(".IsValid()");type=TypeInfo::FromName("bool");at=end;continue;}
                if(type.Type==K::Graph&&!type.IsArray()&&!type.Format)
                {
                    const auto* record=Container(type.Name);bool found=false;
                    if(record)for(const auto& field:record->Fields)if(field.Name.Equals(member)){next=Resolve(field.Type);found=true;break;}
                    if(!found)return false;result=GraphData(result);result.Append("->");result.Append(Name(member));type=next;at=end;continue;
                }
                if(!MemoryLayout::Member(type,member,&Symbols,Current->Declaration,next,offset))return false;
                result.Append(".");result.Append(type.Format && type.Format->Nodes[type.Format->Root].Form==TypeFormat::Kind::Array?member:Name(member));type=next;at=end;
            }
            return true;
        };
        Text member;
        if(Current->ReceiverType.Length()){const auto type=FunctionLookup(Symbols,Current->Declaration).ResolveType(TypeInfo::FromName(Current->Owner.CStr()));if(compositeMember(Text("this"),type,ReceiverObject(),member))return member;}
        for(const auto& param:Current->Parameters)if(compositeMember(param.Name,param.Type,ParameterName(param),member))return member;
        for(const auto& field:Current->Fields)
        {
            Text root=field.IsGlobal?field.Name:Text("this.");if(!field.IsGlobal)root.Append(field.Name);
            Text expression=field.IsGlobal?Name(field.Name):ReceiverFields();if(!field.IsGlobal)expression.Append(Name(field.Name));
            if(compositeMember(root,field.Type,expression,member))return member;
        }
        for(const auto& container:Module.Containers)if(container.Kind==IContainer::ContainerKind::Library)for(const auto& field:container.Fields)
        {Text root=container.Name;root.Append(".");root.Append(field.Declaration?field.Declaration->Name:field.Name);if(p.ParamiterText.Equals(root))return Name(field.Name);if(compositeMember(root,Resolve(field.Type),Name(field.Name),member))return member;}
        for(const auto& slot:Current->Slots)if(compositeMember(slot.Name,slot.Type,slotExpression(slot),member))return member;
        // Member access retains the declared receiver, including parameters whose
        // bound storage symbol is a lowered slot rather than the source name.
        for(const auto& param:Current->Parameters)
        {
            Text bases[2]={param.Name,Text()};
            for(const auto& slot:Current->Slots)if((slot.IsInput || slot.IsOutput) && slot.SourceName.Equals(param.Name))bases[1]=slot.Name;
            for(const auto& base:bases)if(base.Length() && p.ParamiterText.Length()>base.Length() && p.ParamiterText[base.Length()]=='.' && p.ParamiterText.Substring(0,base.Length()).Equals(base))
            {
                const auto type=Resolve(param.Type);if(type.NativeSymbol)continue;Text value=ParameterName(param);
                if(type.Type==K::Graph)value=GraphData(value);value.Append(type.Type==K::Graph ? "->" : ".");value.Append(Name(p.ParamiterText.Substring(base.Length()+1,p.ParamiterText.Length()-base.Length()-1)).CStr());return value;
            }
        }
        // BindOperands emits one entry per parameter in instruction order.
        // Look only at this instruction, rather than rescanning the entire body.
        for(size_t n=OperandOffsets[PC];n<OperandOffsets[PC+1];++n)
        {const auto& ref=Current->Operands[n];if(ref.Argument>=Current->Code[PC].Paramiters.Count() || &Current->Code[PC].Paramiters[ref.Argument]!=&p)continue;
            if(ref.Kind==AssemblyProgram::StorageKind::Parameter && ref.Index<Current->Parameters.Count())return ParameterName(Current->Parameters[ref.Index]);
            if((ref.Kind==AssemblyProgram::StorageKind::InstanceField || ref.Kind==AssemblyProgram::StorageKind::LibraryField) && ref.Index<Current->Fields.Count())
            {const auto& f=Current->Fields[ref.Index];if(f.IsGlobal)return Name(f.Name);Text s=ReceiverFields();s.Append(Name(f.Name).CStr());return s;}
        }
        if(p.ParamiterText.Length()>5 && p.ParamiterText.Substring(0,5).Equals(Text("this."))){Text s=ReceiverFields();s.Append(Name(p.ParamiterText.Substring(5,p.ParamiterText.Length()-5)).CStr());return s;}
        for(const auto& slot:Current->Slots)if(slot.Name.Equals(p.ParamiterText))return slotExpression(slot);
        for(const auto& field:Current->Fields)if(!field.IsGlobal)
        {Text name("this.");name.Append(field.Name.CStr());if(p.ParamiterText.Equals(name)){Text value=ReceiverFields();value.Append(Name(field.Name).CStr());return value;}}
        for(const auto& d:Module.Containers)for(const auto& f:d.Fields)if(f.IsGlobal && p.ParamiterText.Equals(f.Name))return Name(f.Name);
        Fail("Operand cannot be mapped to concrete C++ storage: ");Error.Append(p.ParamiterText);return {};
    }
#include "CppMemory.inc"
    bool EmitCall(const I& op,const State& state,Text& body)
    {
        const auto target=FindCall(*Current,op.Paramiters[0].ParamiterText);
        const auto* decl=CallDeclaration(op);
        if(!decl)return Fail("Call has no resolved declaration.");
        const VE_Reflect::Function* native=nullptr;
        if(target==None || Module.Functions[target].IsExternal)
        {
            const auto* callee=Callee(op.Paramiters[0].ParamiterText);
            if(!callee || !Options.Native)return Fail("Native call requires a compiler-reflected C++ binding.");
            native=Options.Native(Options.Context,*callee,Error);if(!native)return false;
            for(const auto& layer:native->Result.Layers)if(layer.Type==VE_Reflect::Kind::LValueReference || layer.Type==VE_Reflect::Kind::RValueReference)
                return Fail("Native reference returns require alias lowering; copying the referent would change semantics.");

            if(native->Kind!=VE_Reflect::FunctionKind::Free && native->Kind!=VE_Reflect::FunctionKind::Method && native->Kind!=VE_Reflect::FunctionKind::Constructor)return Fail("Unsupported native call category.");
            if(native->Source.File && *native->Source.File)
            {Text include("#include \"");for(const char* c=native->Source.File;*c;++c){const char v=*c=='\\' ? '/' : *c;include.Append(&v,1);}include.Append("\"\n");bool known=false;for(const auto& h:Headers)if(h.Equals(include))known=true;if(!known)Headers.Add(include);}
        }
        Text args,methodReceiver,methodName,afterCall;size_t outIndex=None;bool comma=false;size_t firstArgument=1;
        bool graphNativeReceiver=false;
        const bool nativeMethod=native && native->Kind==VE_Reflect::FunctionKind::Method && !(native->Flags&VE_Reflect::Static);
        if(nativeMethod)
        {
            const bool result=native->Result.Layers.Count && native->Result.Layers[0].Type!=VE_Reflect::Kind::Void;
            if(op.Paramiters.Count()!=native->Parameters.Count+(result ? 1 : 0)+2)return Fail("Native member C++ lowering requires an explicit native receiver operand.");
            firstArgument=2;
            const auto* nativeBinding=Callee(op.Paramiters[0].ParamiterText);
            graphNativeReceiver=nativeBinding && nativeBinding->HasReceiver;
            const auto* receiverPin=decl->GetPin(0);
            if(graphNativeReceiver)
            {
                const Text receiverOwner=op.Paramiters[1].ParamiterText.Equals(Text("this"))?Current->Owner:Resolve(StorageType(op.Paramiters[1])).Name;
                if(!NativeBase(receiverOwner,native->Owner)){Text detail("Native member receiver ");detail.Append(receiverOwner);detail.Append(" does not inherit ");detail.Append(native->Owner);if(const auto* r=Container(receiverOwner)){detail.Append("; bases:");for(const auto& b:r->Bases){detail.Append(" ");detail.Append(b.Name);const auto* parent=Container(b.Name);if(parent){detail.Append(" native=");detail.Append(NativeName(parent->Declaration));for(const auto& a:parent->Declaration->NativeBases){detail.Append("/");detail.Append(a);}}}}return Fail(detail.CStr());}
                methodReceiver=Text("static_cast<");if(native->Flags&VE_Reflect::ConstMethod)methodReceiver.Append("const ");methodReceiver.Append("::");methodReceiver.Append(native->Owner);methodReceiver.Append("*>(vs_graph_get(");methodReceiver.Append(op.Paramiters[1].ParamiterText.Equals(Text("this"))?ReceiverObject():Operand(op.Paramiters[1],state));methodReceiver.Append("))");
            }
            else if(receiverPin && receiverPin->DeclaredType.NativeSymbol)
            {methodReceiver=Text("(");methodReceiver.Append(Operand(op.Paramiters[1],state));methodReceiver.Append(")");}
            else
            {
            methodReceiver=Text("static_cast<");
            if(native->Flags&VE_Reflect::ConstMethod)methodReceiver.Append("const ");
            methodReceiver.Append("::");methodReceiver.Append(native->Owner);methodReceiver.Append("*>(");methodReceiver.Append(Operand(op.Paramiters[1],state));methodReceiver.Append(")");
            }
        }
        if(!native && Module.Functions[target].ReceiverType.Length())
        {
            const auto* binding=Callee(op.Paramiters[0].ParamiterText);
            if((binding && !binding->HasReceiver) || op.Paramiters.Count()<2)return Fail("Graph member call has no explicit receiver operand.");
            firstArgument=2;
            const bool own=op.Paramiters[1].ParamiterText.Equals(Text("this"));
            if(own&&EmitInstanceBody&&GraphConstructor(Programs[target])&&!NativeConstructor(Programs[target]))
            {methodReceiver=Text("this");methodName=Text("__ve_");methodName.Append(MemberNames[target]);methodName.Append("_body");}
            else
            {methodReceiver=own&&EmitInstanceBody?Text("this"):Operand(op.Paramiters[1],state);}

        }
        for(size_t i=firstArgument;i<op.Paramiters.Count();++i)
        {
            const size_t pinIndex=native && !graphNativeReceiver ? i-1 : i-firstArgument;
            if(pinIndex>=decl->Pins.Count())return Fail("Call signature parameter count mismatch.");const auto* pin=decl->GetPin(pinIndex);
            const bool output=pin->Flow==VariableDeclaration::Direction::Out;
            if(Exec(pin->DeclaredType) && !output)continue;
            if(native && output && i-firstArgument>=native->Parameters.Count){outIndex=i;continue;}
            if(comma)args.Append(", ");comma=true;
            size_t booleanRegister=0;
            if(native && Resolve(pin->DeclaredType).Type==K::Enum && Register(op.Paramiters[i].ParamiterText,booleanRegister))
            {
                const auto type=Type(pin->DeclaredType);const auto value=Cast(type.CStr(),Operand(op.Paramiters[i],state));
                if(pin->IsReference)
                {
                    Text temporary("vs_enum_call_");temporary.Append(Number(PC));temporary.Append("_");temporary.Append(Number(i));
                    body.Append("    ");body.Append(type);body.Append(" ");body.Append(temporary);body.Append(" = ");body.Append(value);body.Append(";\n");args.Append(temporary);
                    if(!pin->IsConst){afterCall.Append("    ");afterCall.Append(Reg(booleanRegister,RegisterKind(Resolve(pin->DeclaredType))));afterCall.Append(" = ");afterCall.Append(Cast(ScalarName(RegisterKind(Resolve(pin->DeclaredType))),temporary));afterCall.Append(";\n");}
                }
                else args.Append(value);
            }
            else if(Resolve(pin->DeclaredType).Type==K::Boolean&&(output||(pin->IsReference&&!pin->IsConst))&&Register(op.Paramiters[i].ParamiterText,booleanRegister))
            {
                Text temporary("vs_bool_call_");temporary.Append(Number(PC));temporary.Append("_");temporary.Append(Number(i));
                body.Append("    bool ");body.Append(temporary);body.Append(" = ");
                body.Append(output?Text("false"):Operand(op.Paramiters[i],state));body.Append(";\n");
                args.Append(temporary);
                afterCall.Append("    ");afterCall.Append(Reg(booleanRegister,K::SignedInt));afterCall.Append(" = ");afterCall.Append(temporary);afterCall.Append(" ? 1 : 0;\n");
            }
            else if(!native && pin->DeclaredType.Format && pin->DeclaredType.IsArray() && StorageType(op.Paramiters[i]).IsArray() && !StorageType(op.Paramiters[i]).Format)
            {
                if(output || !pin->IsConst)return Fail("Inline array descriptor arguments must be readonly.");
                args.Append("VoidScriptRuntime::BorrowedFormatArray<");args.Append(Type(pin->DeclaredType));args.Append(">(");args.Append(Operand(op.Paramiters[i],state));args.Append(")");
            }
            else args.Append(Operand(op.Paramiters[i],state,output,Normalize(RegisterKind(Resolve(pin->DeclaredType)))).CStr());
        }
        body.Append("    ");
        if(native&&(native->Flags&VE_Reflect::DelegateBinding))
        {
            const Text name(native->Name);if(!nativeMethod||name.Length()<=4||!name.Substring(0,4).Equals(Text("Bind")))return Fail("Invalid reflected delegate binding.");
            NeedsCallbacks=true;body.Append(methodReceiver);body.Append("->");body.Append(name.Substring(4));body.Append(".Bind([callback=VE_Reflect::Callback(");body.Append(args);body.Append(")](auto... values){void* arguments[]={nullptr,static_cast<void*>(&values)...};callback.Invoke(arguments+1,sizeof...(values));});\n");return !Error.Length();
        }        bool construct=false,enumResult=false;
        if(native && outIndex!=None)
        {
            for(const auto& slot:Current->Slots)if(slot.Type.NativeSymbol && slot.Type.Type!=K::Enum && slot.Name.Equals(op.Paramiters[outIndex].ParamiterText))
            {body.Append(Name(slot.Name).CStr());body.Append(".Construct(");construct=true;break;}
            if(!construct){const auto* pin=decl->GetPin(outIndex-(graphNativeReceiver?2:1));body.Append(Operand(op.Paramiters[outIndex],state,true,Normalize(RegisterKind(Resolve(pin->DeclaredType)))).CStr());body.Append(" = ");}
        }
        size_t enumRegister;
        if(native && outIndex!=None && !construct && native->Result.Layers.Count && native->Result.Layers[0].Type==VE_Reflect::Kind::Enum && Register(op.Paramiters[outIndex].ParamiterText,enumRegister))
        {enumResult=true;body.Append("static_cast<");body.Append(ScalarName(RegisterKind(Resolve(decl->GetPin(outIndex-(graphNativeReceiver?2:1))->DeclaredType))));body.Append(">(");}
        if(nativeMethod){body.Append(methodReceiver);body.Append(!graphNativeReceiver && decl->GetPin(0) && decl->GetPin(0)->DeclaredType.NativeSymbol ? "." : "->");body.Append(native->Name);}
        else if(native){body.Append("::");body.Append(native->Kind==VE_Reflect::FunctionKind::Constructor ? native->Owner : native->QualifiedName);}
        else if(methodReceiver.Length()){if(!methodReceiver.Equals(Text("this")))body.Append("(");body.Append(methodReceiver);if(!methodReceiver.Equals(Text("this")))body.Append(")");body.Append(methodReceiver.Equals(Text("this"))?"->":".");body.Append(methodName.IsEmpty()?MemberNames[target]:methodName);}
        else body.Append(Names[target]);
        body.Append("(");body.Append(args.CStr());body.Append(")");if(construct||enumResult)body.Append(")");body.Append(";\n");body.Append(afterCall);return !Error.Length();
    }
#include "CppStructuredFlow.inc"
    bool Body(Text& output)
    {

        if(Current->IsAsync)return Fail("Async C++ requires host task dispatch; it cannot be emitted as synchronous code.");
        if(Current->Target.Equals(Text("gpu")))return Fail("GPU-only node cannot be emitted as a CPU C++ function.");
        AssemblyLabelIndex labels(*Current);LabelNames=&labels;
        OperandOffsets.Clear();size_t offset=0;
        for(const auto& op:Current->Code){OperandOffsets.Add(offset);offset+=op.Paramiters.Count();}OperandOffsets.Add(offset);
        if(offset!=Current->Operands.Count())return Fail("Instruction/operand index counts differ.");
        VEUtils::Array<unsigned char> usedLabels;usedLabels.Resize(Current->Code.Count());
        for(const auto& op:Current->Code)if(op.Kind==I::Jump){const auto target=Label(op.Paramiters[op.Paramiters.Count()-1].ParamiterText);if(target!=None)usedLabels[target]=1;}
        if(!Analyze())return false;
        if(States[Current->Code.Count()-1].Reachable)
        {
            const auto& end=Current->Code[Current->Code.Count()-1];
            if(end.Kind!=I::Return&&end.Kind!=I::Trap&&!(end.Kind==I::Jump&&end.Paramiters.Count()==1))
            {PC=Current->Code.Count()-1;return Fail("Reachable body falls off the end without ret/jump/trap (VASM MissingReturn).");}
        }
        if(NativeEntryPC)usedLabels[NativeEntryPC]=1;
        if(Current->Declaration&&!Current->Declaration->LiteralBaseField.IsEmpty())output.Append(LiteralBaseInitialization(*Current));
        Text body;
        if(GraphConstructor(*Current)&&!EmitInstanceBody){body.Append("    VoidScriptRuntime::GraphObjectStorage::Make(self);\n");}
        VEUtils::Array<size_t> instructionOffsets;instructionOffsets.Resize(Current->Code.Count()+1);
        for(PC=0;PC<Current->Code.Count();++PC)
        {
            instructionOffsets[PC]=body.Length();
            if(!States[PC].Reachable)continue;
            const auto& op=Current->Code[PC];const auto& state=States[PC];const auto after=Transfer(op,state);
            if(op.Kind==I::Label){if(usedLabels[PC]){body.Append(Name(op.Paramiters[0].ParamiterText).CStr());body.Append(":;\n");}continue;}
            if(op.Kind==I::Return){body.Append("    return;\n");continue;}
            if(op.Kind==I::Trap){body.Append("    abort();\n");continue;}
            if(op.Kind==I::DebugBreak){body.Append("    VS_DEBUGBREAK();\n");continue;}
            if(op.Kind==I::Yield){body.Append("    // synchronous yield: no operation\n");continue;}
            if(op.Kind==I::Call){if(!EmitCall(op,state,body))return false;continue;}
            if(op.Kind==I::Jump || op.Kind==I::Link)
            {
                const auto& target=op.Paramiters[op.Paramiters.Count()-1].ParamiterText;
                body.Append("    ");if(op.Kind==I::Jump && op.Paramiters.Count()==2){body.Append("if (");body.Append(Operand(op.Paramiters[0],state).CStr());body.Append(") { ");}
                if(Current->IsExecOutput(target))
                {bool found=false;for(const auto& p:Current->Parameters)if(p.Name.Equals(target)){body.Append(ParameterName(p).CStr());found=true;break;}if(!found)return Fail("Unresolved exec callback.");body.Append("();");if(op.Kind==I::Jump)body.Append(" return;");}
                else {if(op.Kind==I::Link)return Fail("Local links must be expanded before C++ emission.");body.Append("goto ");body.Append(Name(target).CStr());body.Append(";");}
                if(op.Paramiters.Count()==2)body.Append(" }");body.Append("\n");continue;
            }
            if(op.Kind==I::New || op.Kind==I::Free || op.Kind==I::Fill || op.Kind==I::Copy || op.Kind==I::Cast || op.Kind==I::ReinterpretCast)
            {if(!EmitMemory(op,state,after,body))return false;continue;}
            if(op.Kind==I::Nearest || op.Kind==I::Select)return Fail("Selection instruction needs its defined native implementation.");
            size_t dest=(op.Kind==I::Store || op.Kind==I::Cast || op.Kind==I::ReinterpretCast) ? 1 : 0;
            const K result=Single(ValueType(op.Paramiters[dest],after));
            Text expression;
            if(op.Kind==I::Store)expression=Operand(op.Paramiters[0],state);
            else if(op.Kind==I::Move || op.Kind==I::Load)
            {
                expression=Operand(op.Paramiters[1],state);
                const auto type=StorageType(op.Paramiters[1]);
                if(op.Kind==I::Load && (type.IsArray()||type.Type==K::Struct)){Text address("const_cast<void*>(static_cast<const void*>(&(");address.Append(expression.CStr());address.Append(")))");expression=address;}
            }
            else if(op.Kind==I::Cast || op.Kind==I::ReinterpretCast)
            {
                const auto value=Operand(op.Paramiters[0],state);const char* type=ScalarName(result);if(!type)return Fail("Cast destination has no concrete C++ scalar type.");
                if(op.Kind==I::Cast)
                {
                    const K input=Single(ValueType(op.Paramiters[0],state));
                    if (input==K::MemoryAddress || result==K::MemoryAddress) return Fail("MemoryAddress requires an explicit ReinterpretCast; no numeric pointer conversion is implicit.");
                    expression=Cast(type,value);
                }
                else {expression=Text("vs_bitcast<");expression.Append(type);expression.Append(">(");expression.Append(value.CStr());expression.Append(")");}
            }
            else
            {
                const auto a=Operand(op.Paramiters[1],state);const K input=Single(ValueType(op.Paramiters[1],state));
                const auto b=op.Paramiters.Count()>2 ? Operand(op.Paramiters[2],state) : Text();const bool real=Floating(input);
                if(input==K::MemoryAddress && (op.Kind==I::Add||op.Kind==I::Subtract))
                {
                    const K offsetKind=Single(ValueType(op.Paramiters[2],state));TypeInfo offsetType;offsetType.Type=offsetKind;
                    if(!offsetType.IsInteger())return Fail("Address offsets must be integer byte counts.");
                    if(offsetType.IsSignedInteger()){body.Append("    if (");body.Append(b);body.Append(" < 0) abort();\n");}
                    body.Append("    if (static_cast<uint64_t>(");body.Append(b);body.Append(op.Kind==I::Add ? ") > UINTPTR_MAX-reinterpret_cast<uintptr_t>(" : ") > reinterpret_cast<uintptr_t>(");body.Append(a);body.Append(")) abort();\n");
                    expression=Text("reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(");expression.Append(a);expression.Append(op.Kind==I::Add ? ")+static_cast<uintptr_t>(" : ")-static_cast<uintptr_t>(");expression.Append(b);expression.Append("))");

                }
                else
                {
                if(op.Paramiters.Count()>2)
                {
                    const K right=Single(ValueType(op.Paramiters[2],state));
                    // The interpreter reads bool storage/registers as a 0/1 i32.
                    // Preserve that rule for comparisons and logical bit operations.
                    const bool logical=(op.Kind>=I::Equal&&op.Kind<=I::LessThanEqual)||op.Kind==I::And||op.Kind==I::Or||op.Kind==I::XOr;
                    const bool boolInt=logical&&((input==K::Boolean&&right==K::SignedInt)||(input==K::SignedInt&&right==K::Boolean));
                    if(input!=right&&!boolInt)return Fail("Arithmetic operands have different types; insert an explicit Cast node.");
                }
                if(input==K::MemoryAddress && op.Kind!=I::Equal && op.Kind!=I::NotEqual) return Fail("MemoryAddress supports copying and equality, not numeric arithmetic.");
                switch(op.Kind)
                {
                case I::Add:case I::Subtract:case I::Multiply:
                    expression=Binary(real ? a : Cast("uint64_t",Cast(Unsigned(input),a)),op.Kind==I::Add ? " + " : op.Kind==I::Subtract ? " - " : " * ",real ? b : Cast("uint64_t",Cast(Unsigned(input),b)));break;
                case I::Divide:expression=Binary(a," / ",b);break;
                case I::Remainder:if(real){expression=Text("fmod(");expression.Append(a.CStr());expression.Append(", ");expression.Append(b.CStr());expression.Append(")");}else expression=Binary(a," % ",b);break;
                case I::And:expression=Binary(a," & ",b);break;case I::Or:expression=Binary(a," | ",b);break;case I::XOr:expression=Binary(a," ^ ",b);break;
                case I::LeftShift:case I::RightShift:
                {const auto shift=Binary(Cast("uint64_t",b)," % ",Text(input==K::SignedLong || input==K::UnsignedLong ? "64" : input==K::SignedByte || input==K::UnsignedByte ? "8" : input==K::SignedShort || input==K::UnsignedShort ? "16" : "32"));expression=Binary(op.Kind==I::LeftShift ? Cast(Unsigned(input),a) : a,op.Kind==I::LeftShift ? " << " : " >> ",shift);break;}
                case I::Equal:expression=Binary(a," == ",b);break;case I::NotEqual:expression=Binary(a," != ",b);break;
                case I::LessThan:expression=Binary(a," < ",b);break;case I::GreaterThan:expression=Binary(a," > ",b);break;
                case I::LessThanEqual:expression=Binary(a," <= ",b);break;case I::GreaterThanEqual:expression=Binary(a," >= ",b);break;
                case I::Min:case I::Max:
                    if(real){expression=Text(op.Kind==I::Min ? "vs_min(" : "vs_max(");expression.Append(a.CStr());expression.Append(", ");expression.Append(b.CStr());expression.Append(")");}
                    else {expression=Text("(");expression.Append(Binary(a,op.Kind==I::Min ? " < " : " > ",b).CStr());expression.Append(" ? ");expression.Append(a.CStr());expression.Append(" : ");expression.Append(b.CStr());expression.Append(")");}break;
                case I::Negation:expression=Binary(Text("0")," - ",real ? a : Cast(Unsigned(input),a));break;
                case I::Absolute:if(real){expression=Text("fabs(");expression.Append(a.CStr());expression.Append(")");}else{expression=Text("(");expression.Append(a.CStr());expression.Append(" < 0 ? ");expression.Append(Binary(Text("0")," - ",Cast(Unsigned(input),a)).CStr());expression.Append(" : ");expression.Append(a.CStr());expression.Append(")");}break;
                case I::Sqrt:case I::Floor:case I::Ceil:case I::Truncate:case I::Copysign:
                    expression=Text(op.Kind==I::Sqrt ? "sqrt(" : op.Kind==I::Floor ? "floor(" : op.Kind==I::Ceil ? "ceil(" : op.Kind==I::Truncate ? "trunc(" : "copysign(");expression.Append(a.CStr());if(op.Kind==I::Copysign){expression.Append(", ");expression.Append(b.CStr());}expression.Append(")");break;
                default:return Fail("Unsupported instruction.");
                }
                }
            }
            if(op.Kind==I::Move || op.Kind==I::Load || op.Kind==I::Store)
            {
                const K source=Single(ValueType(op.Paramiters[op.Kind==I::Store ? 0 : 1],state));
                if (!(op.Kind==I::Load && (StorageType(op.Paramiters[1]).IsArray() || source==K::Struct || source==K::Graph || source==K::Wildcard)) && (source==K::MemoryAddress)!=(result==K::MemoryAddress)) return Fail("MemoryAddress has no implicit conversion to or from integers or other scalar types.");
            }
            const auto destination=Operand(op.Paramiters[dest],after,true,result);
            body.Append("    ");body.Append(destination.CStr());body.Append(" = ");
            if(StorageType(op.Paramiters[dest]).Type==K::Enum)body.Append(Cast(Type(StorageType(op.Paramiters[dest])).CStr(),expression));else if(const char* type=ScalarName(result))body.Append(Cast(type,expression).CStr());else body.Append(expression.CStr());body.Append(";\n");
            if(Error.Length())return false;
        }
        instructionOffsets[Current->Code.Count()]=body.Length();
        Text structured;const bool structuredBody=StructureBody(body,instructionOffsets,structured);
        if(structuredBody)body=static_cast<Text&&>(structured);
        else
        {
            if(Options.StructureControlFlow)++UnstructuredFunctions;
            if(NativeEntryPC)
            {
                Text entered=body.Substring(0,instructionOffsets[0]);entered.Append("    goto ");entered.Append(Name(Current->Entries[0]));entered.Append(";\n");entered.Append(body.Substring(instructionOffsets[0]));body=static_cast<Text&&>(entered);
            }
        }
        for(size_t r=0;r<100;++r)for(size_t t=1;t<32;++t)if(Used[r][t])
        {output.Append("    ");output.Append(ScalarName(static_cast<K>(t)));output.Append(" ");output.Append(Reg(r,static_cast<K>(t)).CStr());output.Append(";\n");}
        for(const auto& slot:Current->Slots)if(!slot.IsInput && !slot.IsOutput && (!slot.Type.NativeSymbol || slot.Type.Type==K::Enum) && (slot.IsAddressTaken || slot.Type.Type==K::Struct || slot.Type.Type==K::Enum || slot.Type.Type==K::Graph || slot.Type.Type==K::Interface))
        {output.Append("    ");output.Append(Type(slot.Type).CStr());output.Append(" ");output.Append(Name(slot.Name).CStr());
            if(slot.Declaration && slot.Declaration->Construct){AssemblyProgram::Field local;local.Owner=Current->Owner;local.Owner.Append(Current->Name);local.Name=slot.Name;local.Type=slot.Type;local.Declaration=slot.Declaration;output.Append(Initializer(local));}
            else if(slot.Declaration&&slot.Declaration->HasDefault&&slot.Declaration->Default&&(slot.Declaration->Default->IsArray||slot.Declaration->Default->IsGroup)){output.Append("=");output.Append(FormatInitializer(slot.Type,slot.Declaration->Default.Get()));}
            else {output.Append("=vs_default_value<");output.Append(Type(slot.Type));output.Append(">(0)");}output.Append(";\n");}
        // Native record temporaries stay real typed storage, never a boxed register.
        for(const auto& slot:Current->Slots)if(!slot.IsInput && !slot.IsOutput && slot.Type.NativeSymbol && slot.Type.Type!=K::Enum)
        {
            output.Append("    ");if(slot.Type.NativeSymbol)output.Append("vs_native_slot<");output.Append(Type(slot.Type));if(slot.Type.NativeSymbol)output.Append(">");output.Append(" ");output.Append(Name(slot.Name));if(!slot.Type.NativeSymbol)output.Append("{}");output.Append(";\n");
        }
        if(Current->ReceiverType.Length()&&!EmitInstanceBody && !strstr(body.CStr(),"self"))output.Append("    (void)self;\n");
        output.Append(body.CStr());return !Error.Length();
    }
    Text FormatInitializer(const TypeInfo& input,const VariableDeclaration::Value* value,bool typedArray=false)
    {
        const auto type=Resolve(input);
        VariableDeclaration::Value textInitializer;Text textError;if(!CompositeInitializer::NormalizeText(type,value,textInitializer,value,textError)){Fail(textError.CStr());return {};}
        if(!type.Format && type.IsArray())
        {
            if(!value)return Text("{}");if(!value->IsArray){Fail("Fixed scalar arrays require [...] initializers.");return {};}
            auto element=type;element.ArrayShape.Clear();Text result=typedArray?Type(type):Text();result.Append("{");for(size_t n=0;n<value->Elements.Count();++n){if(n)result.Append(",");result.Append(FormatInitializer(element,value->Elements[n].Get()));}result.Append("}");return result;
        }
        if(!value){Text result=Type(type);result.Append("{}");return result;}
        if(type.Format)
        {
            const auto& tree=*type.Format;const auto& node=tree.Nodes[tree.Root];Text result=Type(type);
            if(node.Form==TypeFormat::Kind::Array)
            {
                if(!value->IsArray&&!(value->IsGroup&&CompositeInitializer::SingleFieldArray(tree,tree.Root))){Fail("Composite arrays require [...] initializers.");return {};}
                CompositeInitializer::Values elements;Text error;if(!CompositeInitializer::Expand(tree,tree.Root,*value,elements,error)){Fail(error.CStr());return {};}
                size_t count=0;if(!tree.FixedCount(tree.Root,count) || (count&&elements.Count()>count)){Fail("Invalid composite array initializer extent.");return {};}
                if(!elements.Count()){result.Append("{}");return result;}
                result.Append("::Values(");for(size_t n=0;n<elements.Count();++n){if(n)result.Append(",");result.Append(FormatInitializer(tree.SubType(node.Element),elements[n],true));}result.Append(")");return result;
            }
            if((!value->IsGroup&&node.Members.Count()!=1) || (value->IsGroup&&value->Elements.Count()>node.Members.Count())){Fail("Composite groups require {...} initializers in member order.");return {};}
            result.Append("{");for(size_t n=0;n<node.Members.Count();++n){if(n)result.Append(",");result.Append(FormatInitializer(tree.SubType(node.Members[n].Type),CompositeInitializer::MemberValue(node,value,n)));}result.Append("}");return result;
        }
        if(type.Type==K::Struct)
        {
            const auto* record=Container(type.Name);if(!record || !value->IsGroup || value->Elements.Count()>record->Fields.Count()){Fail("Invalid nominal struct initializer.");return {};}
            const size_t count=record->Fields.Count();if(UnionRecord(*record)){Fail("Union-containing values use default construction followed by explicit field writes.");return {};}
            Text result=Type(type);result.Append("{");for(size_t n=0;n<count;++n)
            {if(n)result.Append(",");const auto& field=record->Fields[n];const auto* initial=n<value->Elements.Count()?value->Elements[n].Get():field.Declaration&&field.Declaration->HasDefault?field.Declaration->Default.Get():nullptr;result.Append(FormatInitializer(field.Type,initial));}result.Append("}");return result;
        }
        P literal;for(const auto& token:value->Tokens)if(!token.IsTrivia())literal.ParamiterText.Append(token.text);
        if(type.IsWildcard())
        {
            TypeInfo actual;if(!AssemblyValidator::TryLiteralType(literal.ParamiterText,actual)){Fail("Wildcard initializer requires a scalar literal.");return {};}
            literal.DefincionType=actual;Text result("vs_make_wildcard(");result.Append(actual.Type==K::Boolean?Cast("bool",Literal(literal)):Literal(literal));result.Append(",\"");result.Append(actual.Name);result.Append("\")");return result;
        }
        literal.DefincionType=type;
        if(type.Type==K::Enum){MemoryLayout::Info layout;if(!MemoryLayout::Get(type,&Symbols,nullptr,layout)){Fail("Enum layout unavailable.");return {};}literal.DefincionType=layout.Primitive;}
        return Literal(literal);
    }
#include "CppGraphLifecycle.inc"
    static Text PayloadName(const NodeLowerer::Data& d)
    {for(const auto& field:d.Fields)if(field.Name.Equals(Text("Data")))return Text("__Payload");return Text("Data");}
    static bool UnionRecord(const NodeLowerer::Data& d){const auto* structure=dynamic_cast<const StructDeclaration*>(d.Declaration);return structure&&structure->IsUnion;}
    bool RecordDefinition(const NodeLowerer::Data& d)
    {
        TypeInfo builtin;if(TypeInfo::TryBuiltin(d.Name.CStr(),builtin))return true;
        if(d.Declaration&&d.Declaration->IsSyntheticFormat){Type(d.Declaration->CompilerValueType);DefinedRecords.Add(d.Name);return Error.IsEmpty();}
        for(const auto& record:DefinedRecords)if(record.Equals(d.Name))return true;
        for(const auto& record:ActiveRecords)if(record.Equals(d.Name))return Fail("Recursive by-value native record layout.");
        ActiveRecords.Add(d.Name);const bool primary=GenericArray(d);const auto baseName=TemplateBase(d);

        if(Closed(d))for(const auto& argument:d.Declaration->ClosedTemplate->Arguments)if(argument.IsType)
        {
            Type(argument.Type);const auto type=Resolve(argument.Type);if(const auto* dependency=Container(type.Name))if(NativeName(dependency->Declaration).IsEmpty()&&(dependency->Kind==IContainer::ContainerKind::Graph||dependency->Kind==IContainer::ContainerKind::Struct))if(!RecordDefinition(*dependency))return false;
        }
        if(primary)
        {
            for(const auto& existing:DefinedPrimaryTemplates)if(existing.Equals(baseName)){DefinedRecords.Add(d.Name);ActiveRecords.RemoveAt(ActiveRecords.Count()-1);return true;}
            if(!d.Declaration->RuntimeTemplateFallback)for(const auto& candidate:Module.Containers)if(candidate.Declaration&&candidate.Declaration->RuntimeTemplateFallback&&TemplateBase(candidate).Equals(baseName))
            {if(!RecordDefinition(candidate))return false;DefinedRecords.Add(d.Name);ActiveRecords.RemoveAt(ActiveRecords.Count()-1);return true;}
        }
        // Inline member bodies require complete types for their local storage,
        // even when those types are not persistent fields of the graph.
        for(size_t n=0;n<Programs.Count();++n)if(Keep[n]&&Programs[n].Owner.Equals(d.Name))
            for(const auto& slot:Programs[n].Slots)
            {
                const auto type=FunctionLookup(Symbols,Programs[n].Declaration).ResolveType(slot.Type);
                const auto* dependency=Container(type.Name);
                if(dependency&&dependency!=&d&&NativeName(dependency->Declaration).IsEmpty()&&(dependency->Kind==IContainer::ContainerKind::Graph||dependency->Kind==IContainer::ContainerKind::Struct))
                    if(!RecordDefinition(*dependency))return false;
            }
        Text definition;
        if(Closed(d))definition.Append(primary?TemplateHeader(d):Text("template<>\n"));
        definition.Append(d.IsExported?"struct VS_EXPORT ":"struct ");definition.Append(primary?baseName:RecordName(d.Name));
        if(d.Kind==IContainer::ContainerKind::Graph){definition.Append("\n{\n    struct ");definition.Append(PayloadName(d));}
        if(d.Kind==IContainer::ContainerKind::Graph)
        {
            bool first=true;for(const auto& declaredBase:d.Bases)
            {
                const auto base=FunctionLookup(Symbols,d.Declaration).ResolveType(declaredBase);const auto* parent=Container(base.Name);if(!parent){Fail("Unresolved graph base; include its generated declaration before C++ generation: ");Error.Append(declaredBase.Name);return false;}
                const auto native=NativeName(parent->Declaration);if(parent->Kind==IContainer::ContainerKind::Interface)continue;
                if(native.IsEmpty()&&parent->Kind!=IContainer::ContainerKind::Graph)return Fail("Graph extension requires a graph/native class base.");
                if(native.IsEmpty()&&!RecordDefinition(*parent))return false;
                if(parent->Declaration)for(const auto& section:parent->Declaration->Attributes)for(const auto& attr:section.Attributes)if(attr.Name.Equals(Text("NativeCppHeader")))for(const auto& token:attr.Arguments)if(token.text.Length()>1&&token.text[0]=='"'){Text header("#include ");header.Append(token.text);header.Append("\n");bool known=false;for(const auto& existing:Headers)if(existing.Equals(header))known=true;if(!known)Headers.Add(header);}
                definition.Append(first?" : public ":", public ");first=false;
                if(native.Length()){definition.Append("::");definition.Append(native);}else{definition.Append(RecordName(parent->Name));definition.Append("::Data");}
            }
        }
        definition.Append(d.Kind==IContainer::ContainerKind::Graph?"\n    {\n":"\n{\n");
        if(d.Kind==IContainer::ContainerKind::Graph&&!Options.NativeLifetimePolicy.IsEmpty()&&!DirectNativeBase(d).IsEmpty())
        {
            definition.Append("        template<class T>using __ve_native_lifetime=");definition.Append(Options.NativeLifetimePolicy);definition.Append("<T>;\n");
            Text header("#include \"");header.Append(Options.NativeLifetimeHeader);header.Append("\"\n");bool known=false;for(const auto& h:Headers)if(h.Equals(header))known=true;if(!known)Headers.Add(header);
        }
        if(d.Kind==IContainer::ContainerKind::Graph)
        {
            size_t nativeBases=0;Text native;
            for(const auto& base:d.Bases){const auto type=FunctionLookup(Symbols,d.Declaration).ResolveType(base);const auto* parent=Container(type.Name);if(parent){const auto name=NativeName(parent->Declaration);if(name.Length()){native=name;++nativeBases;}}}
            if(nativeBases==1){Text shortName=native;size_t at=shortName.Length();while(at&&shortName[at-1]!=':')--at;shortName=shortName.Substring(at);definition.Append("        using ::");definition.Append(native);definition.Append("::");definition.Append(shortName);definition.Append(";\n");}
            bool nativeCopy=false;for(const auto& function:Programs)if(function.Owner.Equals(d.Name)&&Marked(function,"NativeCppCopyConstructor"))nativeCopy=true;
            bool nativeDefault=false;for(const auto& function:Programs)if(function.Owner.Equals(d.Name)&&Marked(function,"NativeCppConstructor")&&!function.Parameters.Count())nativeDefault=true;
            if(nativeDefault&&nativeBases==1){definition.Append("        ");definition.Append(PayloadName(d));definition.Append("()=default;\n");}
            if(nativeCopy&&nativeBases==1){definition.Append("        explicit ");definition.Append(PayloadName(d));definition.Append("(const ::");definition.Append(native);definition.Append("& source) : ::");definition.Append(native);definition.Append("(source) {}\n");}
            for(size_t n=0;n<Programs.Count();++n)if(Programs[n].Owner.Equals(d.Name)&&NativeConstructor(Programs[n])&&nativeBases!=1)return Fail("NativeCppConstructor requires exactly one direct native class base.");
        }
        if(d.Kind==IContainer::ContainerKind::Graph){definition.Append("        ~");definition.Append(PayloadName(d));definition.Append(primary?"()=default;\n":"();\n");}
        size_t activeUnion=0;
        for(const auto& field:d.Fields)
        {
            const size_t group=field.Declaration?field.Declaration->UnionGroup:0;
            if(group!=activeUnion){if(activeUnion)definition.Append("    };\n");if(group)definition.Append("    union\n    {\n");activeUnion=group;}
            const auto resolved=Resolve(field.Type);if(resolved.Type==K::Graph&&!resolved.IsArray()&&!resolved.Format){const auto* dependency=Container(resolved.Name);if(dependency&&!NativeName(dependency->Declaration).Length()&&!RecordDefinition(*dependency))return false;}
            definition.Append(d.Kind==IContainer::ContainerKind::Graph||group?"        ":"    ");definition.Append(QualifiedType(field.Type,field.IsReadOnly&&!LiteralBaseStorage(d,field)));definition.Append(" ");definition.Append(Name(field.Name));if(!group)definition.Append(Initializer(field));definition.Append(";\n");
        }
        if(activeUnion)definition.Append("    };\n");
        if(d.Kind==IContainer::ContainerKind::Graph)
        {
            definition.Append("    };\n");if(!PayloadName(d).Equals(Text("Data")))definition.Append("    using Data=__Payload;\n");
            definition.Append(primary?"\n    static const VE_TypeInfo& GetTypeInfo(){return vs_graph_type<":"\n    static const VE_TypeInfo& GetTypeInfo();\n");
            if(primary){definition.Append(GenericSelf(d));definition.Append(">();}\n");}
            definition.Append("    static const VE_VTable& GetVTable(){return *GetTypeInfo().VTable;}\n    VE_EventTable& GetEvents(){return VoidScriptRuntime::GraphObjectStorage::Events(__Object);}\n    VE_RuntimeObject<VE_Graph<Data>> __Object{vs_graph_type<");definition.Append(RecordName(d.Name));definition.Append(">(),{}};\n");
            definition.Append("    static ");definition.Append(baseName);definition.Append(" __ve_null(){return ");definition.Append(baseName);definition.Append("(vs_null_graph); }\n");
            if(!GraphDestroy(d.Name).Equals(Text("nullptr")))
            {definition.Append("    static void __ve_release(VE_RuntimeObject<VE_Graph<Data>> object)\n    {\n        ");definition.Append(baseName);definition.Append(" view(vs_null_graph);view.__Object=object;view.Destroy();\n    }\n");}
        }
        if(UnionRecord(d))
        {
            definition.Append("    ");definition.Append(primary?baseName:RecordName(d.Name));definition.Append("()");
            size_t previousGroup=0;bool first=true;
            for(const auto& field:d.Fields)if(field.Declaration&&field.Declaration->UnionGroup&&field.Declaration->UnionGroup!=previousGroup)
            {previousGroup=field.Declaration->UnionGroup;definition.Append(first?" : ":", ");first=false;definition.Append(Name(field.Name));definition.Append("{}");}
            definition.Append(" {}\n");
        }
        const auto* previous=PrimaryRecord;PrimaryRecord=primary?&d:nullptr;
        if(d.Kind==IContainer::ContainerKind::Graph)definition.Append(GraphCppLifecycle(d));else definition.Append("    static const VE_TypeInfo& GetTypeInfo();\n");
        bool buffer=false;
        if(d.Kind==IContainer::ContainerKind::Graph)for(size_t n=0;n<Programs.Count();++n)if(Keep[n]&&Programs[n].ReceiverType.Length()&&Programs[n].Owner.Equals(d.Name))
        {
            if(primary&&GraphConstructor(Programs[n])&&Programs[n].Parameters.Count()){if(buffer)continue;buffer=true;}
            definition.Append(primary?LiftArrayMember(d,n):GraphMemberBodies[n]);
        }
        PrimaryRecord=previous;definition.Append("};\n\n");if(primary){definition=LiftArrayText(d,definition);DefinedPrimaryTemplates.Add(baseName);}
        FormatDefinitions.Append(definition);DefinedRecords.Add(d.Name);ActiveRecords.RemoveAt(ActiveRecords.Count()-1);return Error.IsEmpty();
    }
    Text Initializer(const AssemblyProgram::Field& field)
    {
        if(field.Declaration && field.Declaration->Construct)
        {
            const auto& create=*field.Declaration->Construct;const auto type=Resolve(field.Type);const auto* record=Container(type.Name);
            if(!record){Fail("Missing array implementation declaration.");return {};}
            size_t target=None;for(size_t n=0;n<Programs.Count();++n)if(Programs[n].Owner.Equals(type.Name)&&Programs[n].Name.Equals(create.ConstructorName)){target=n;break;}
            if(target==None||Programs[target].Parameters.Count()!=1){Fail("Missing captured array constructor.");return {};}
            Text key("construct_");key.Append(field.Owner);key.Append("_");key.Append(field.Name);Text factory=Name(key);
            const auto valueType=Type(type);FactoryDeclarations.Append("static ");FactoryDeclarations.Append(valueType);FactoryDeclarations.Append(" ");FactoryDeclarations.Append(factory);FactoryDeclarations.Append("();\n");
            Text body("static ");body.Append(valueType);body.Append(" ");body.Append(factory);body.Append("()\n{\n    ");body.Append(valueType);body.Append(" result(vs_null_graph);\n    auto buffer=");body.Append(FormatInitializer(create.BufferType,create.Initializer.Get()));body.Append(";\n    ");body.Append("result.");body.Append(MemberNames[target]);body.Append("(");
            if(Programs[target].Parameters[0].Type.Format)body.Append("buffer");
            else
            {
                const auto& tree=*create.BufferType.Format;auto element=tree.SubType(tree.Nodes[tree.Root].Element);size_t count=0;if(!tree.FixedCount(tree.Root,count)){Fail("Unresolved array buffer count.");return {};}
                body.Append("*reinterpret_cast<const vs_array<");body.Append(Type(element));body.Append(",");body.Append(Number(count));body.Append(">*>(buffer.Data)");
            }
            body.Append(");\n    return result;\n}\n");FactoryDefinitions.Append(body);Text result(" = ");result.Append(factory);result.Append("()");return result;
        }
        if(!field.Type.Format&&!field.Type.IsArray()&&Resolve(field.Type).Type==K::Graph&&(!field.Declaration||!field.Declaration->HasDefault))
        {return Text("{vs_null_graph}");}
        if(field.Type.Format||Resolve(field.Type).Type==K::Struct){Text value(" = ");value.Append(FormatInitializer(Resolve(field.Type),field.Declaration&&field.Declaration->HasDefault?field.Declaration->Default.Get():nullptr));return value;}
        if(!field.Declaration || !field.Declaration->HasDefault || !field.Declaration->Default)return Text("{}");
        if(field.Type.IsArray())
        {
            Text value("=");
            for(const auto& token:field.Declaration->Default->Tokens)if(!token.IsTrivia())value.Append(token.text.Equals(Text("[")) ? "{" : token.text.Equals(Text("]")) ? "}" : token.text.CStr());
            return value;
        }
        P p;p.DefincionType=Resolve(field.Type);p.Operand=I::OperandKind::Value;
        for(const auto& token:field.Declaration->Default->Tokens)if(!token.IsTrivia())p.ParamiterText.Append(token.text.CStr());
        Text out(" = ");out.Append(Literal(p).CStr());return out;
    }
    #include "CppReflection.inc"
    #include "CppNativeModule.inc"
    bool Generate(Text& output)
    {
#ifdef VOIDSCRIPT_COMPILE_PROFILE
        clock_t phase=clock();
#endif
        if(!Module.Success)return Fail("The input module has not lowered successfully.");if(!Select())return false;
        VS_CPP_PHASE("select");
        // Consume the same immutable, resolved module used by the VM.
        // Re-running resolution here duplicates the completed compiler pipeline.
        for(size_t i=0;i<Programs.Count();++i)if(Keep[i])
        {
            Current=&Programs[i];PC=0;
            for(const auto& op:Current->Code)if(op.Kind==I::Link)return Fail("Expand links during module lowering before C++ generation.");
            AssemblyValidator::Context context;context.Symbols=&Symbols;context.Scope=Current->Declaration;context.Owner=NodeLowerer::FindOwner(Symbols,*Current->Declaration);
            const auto validated=AssemblyValidator::Validate(Programs[i],context);
            if(!validated.Success){Error=validated.Failure.Message;return false;}

        }
        VS_CPP_PHASE("validation");
        Text declarations,bodies;GraphMemberBodies.Resize(Programs.Count());
        for(size_t i=0;i<Programs.Count();++i)if(Keep[i])
        {
            Current=&Programs[i];
            if(Current->CompilerValueOperation)continue;
            if(!Current->ReceiverType.Length())
            {const auto signature=Signature(i);declarations.Append(signature);declarations.Append(";\n");bodies.Append(signature);bodies.Append("\n{\n");if(!Body(bodies))return false;bodies.Append("}\n\n");continue;}
            Text method;
            if(GraphLifecycle(*Current))
            {
                method.Append("    ");method.Append(Signature(i,true));method.Append("\n    {\n");
                Text user("__ve_");user.Append(MemberNames[i]);user.Append("_body");
                if(GraphConstructor(*Current))
                {
                    const bool nativeCopy=Marked(*Current,"NativeCppCopyConstructor");
                    const auto* record=Container(Current->Owner);const auto nativeBase=record?DirectNativeBase(*record):Text();
                    if(nativeCopy&&Current->Parameters.Count()==1)
                    {method.Append("        if(VoidScriptRuntime::GraphObjectStorage::Valid(__Object) && __Object.__Data.__Sharded==");method.Append(ParameterName(Current->Parameters[0]));method.Append(".__Object.__Data.__Sharded)return;\n");}
                    if(!NativeConstructor(*Current)||nativeCopy||!Marked(*Current,"BaseImplementation")){method.Append("        ");method.Append(GraphPrepare(Text("(*this)"),Current->Owner));method.Append(";\n");}
                    else{method.Append("        if(!__Object.__Data.__Sharded){");method.Append(GraphPrepare(Text("(*this)"),Current->Owner));method.Append(";}\n");}
                    if(NativeConstructor(*Current)||!NativeConstructors(Current->Owner))
                    {
                        method.Append("        VoidScriptRuntime::GraphObjectStorage::Make(__Object");
                        if(NativeConstructor(*Current))for(const auto& parameter:Current->Parameters)
                        {if(parameter.IsOutput||Exec(parameter.Type))return Fail("NativeCppConstructor accepts only data input parameters.");method.Append(",");if(nativeCopy){method.Append("static_cast<const ::");method.Append(nativeBase);method.Append("&>(*vs_graph_get(");method.Append(ParameterName(parameter));method.Append("))");}else method.Append(ParameterName(parameter));}
                        method.Append(");\n");
                    }
                    if(record&&record->Declaration&&record->Declaration->CompilerLiteralExtension.IsArray()&&Current->Parameters.Count()&&Current->Parameters[0].Type.IsArray())
                    {
                        bool base=false;for(const auto& field:record->Fields)if(field.Name.Equals(Text("base")))base=true;
                        if(base)
                        {
                            const auto& input=Current->Parameters[0];Text data=ParameterName(input),count;
                            if(input.Type.Format){count=data;count.Append(".Count");data.Append(".Data");}
                            else {MemoryRange range;Text shape=input.Type.Name;shape.Append(input.Type.ArrayShape);if(!MemoryRange::Parse(shape,range))return Fail("Invalid literal base buffer shape.");count=Number(size_t(range.End.Value));}
                            method.Append("        if(!vs_graph_get(*this)->base.Initialize(");method.Append(count);method.Append(",");method.Append(data);method.Append(",");method.Append(count);method.Append("))abort();\n");
                        }
                    }
                    method.Append("        this->");method.Append(user);method.Append("(");
                    for(size_t p=0;p<Current->Parameters.Count();++p){if(p)method.Append(",");method.Append(ParameterName(Current->Parameters[p]));}method.Append(");\n");
                }
                else
                {method.Append("        auto object=__Object;\n        if(!VoidScriptRuntime::GraphObjectStorage::BeginDestroy(object)){__Object.__Data.__Sharded=nullptr;VoidScriptRuntime::GraphObjectStorage::ReleaseOwner(object);return;}\n        try{this->");method.Append(user);method.Append("();}catch(...){vs_graph_storage.FinishDestroy(object);__Object.__Data.__Sharded=nullptr;VoidScriptRuntime::GraphObjectStorage::ReleaseOwner(object);throw;}\n        vs_graph_storage.FinishDestroy(object);\n        __Object.__Data.__Sharded=nullptr;\n        VoidScriptRuntime::GraphObjectStorage::ReleaseOwner(object);\n");}
                method.Append("    }\nprivate:\n    ");method.Append(Signature(i,true,true));method.Append("\n    {\n");
                EmitInstanceBody=true;Text memberBody;if(!Body(memberBody))return false;EmitInstanceBody=false;for(size_t start=0;start<memberBody.Length();){size_t end=start;while(end<memberBody.Length()&&memberBody[end]!='\n')++end;method.Append("    ");method.Append(memberBody.Substring(start,end-start));method.Append("\n");start=end+1;}method.Append("    }\npublic:\n");
            }
            else
            {method.Append("    ");method.Append(Signature(i,true));method.Append("\n    {\n");
                if(!NativeConstructors(Current->Owner)&&Current->Name.Equals(Text("Copy")) && Current->Parameters.Count()==1 && Current->Parameters[0].IsReference && Current->Parameters[0].IsReadOnly && Resolve(Current->Parameters[0].Type).Type==K::Graph && Resolve(Current->Parameters[0].Type).Name.Equals(Current->Owner))
                {
                    const auto source=ParameterName(Current->Parameters[0]);
                    method.Append("        if(!VoidScriptRuntime::GraphObjectStorage::Valid(");method.Append(source);method.Append(".__Object)){__ve_reset();return;}\n        if(!VoidScriptRuntime::GraphObjectStorage::Valid(__Object)){");method.Append(GraphPrepare(Text("(*this)"),Current->Owner));method.Append(";VoidScriptRuntime::GraphObjectStorage::Make(__Object); }\n");
                }
                EmitInstanceBody=true;Text memberBody;if(!Body(memberBody))return false;EmitInstanceBody=false;for(size_t start=0;start<memberBody.Length();){size_t end=start;while(end<memberBody.Length()&&memberBody[end]!='\n')++end;method.Append("    ");method.Append(memberBody.Substring(start,end-start));method.Append("\n");start=end+1;}method.Append("    }\n");}
            GraphMemberBodies[i]=method;
        }
        VS_CPP_PHASE("bodies");
        Current=nullptr;Text data,forwards;
        VEUtils::Array<Text> forwardTemplates;
        for(const auto& d:Module.Containers)if(d.Kind==IContainer::ContainerKind::Graph || d.Kind==IContainer::ContainerKind::Struct || d.Kind==IContainer::ContainerKind::Interface)
        {
            if(d.Declaration&&d.Declaration->IsSyntheticFormat&&d.Declaration->CompilerValueType.Format&&d.Declaration->CompilerValueType.Format->Nodes[d.Declaration->CompilerValueType.Format->Root].Form==TypeFormat::Kind::Array)continue;
            if(NativeName(d.Declaration).Length())continue;TypeInfo builtin;if(TypeInfo::TryBuiltin(d.Name.CStr(),builtin))continue;
            if(Closed(d)){bool known=false;const auto name=TemplateBase(d);for(const auto& existing:forwardTemplates)if(existing.Equals(name))known=true;if(known)continue;forwardTemplates.Add(name);forwards.Append(TemplateHeader(d,true));forwards.Append("struct ");forwards.Append(name);forwards.Append(";\n");}
            else{forwards.Append(d.IsExported?"struct VS_EXPORT ":"struct ");forwards.Append(Name(d.Name));forwards.Append(";\n");}
        }
        for(const auto& d:Module.Containers)
        {
            if(d.Kind==IContainer::ContainerKind::Library)
            {for(const auto& f:d.Fields)
                {
                    const bool deferred=Options.EmitNativeModule&&f.Declaration&&f.Declaration->Construct;
                    if(deferred)
                    {
                        const auto initializer=Initializer(f);Text storage=Name(f.Name);if(f.IsReadOnly)storage.Append("__storage");
                        data.Append(QualifiedType(f.Type,false));data.Append(" ");data.Append(storage);data.Append("{vs_null_graph};\n");
                        if(f.IsReadOnly){data.Append("const ");data.Append(Type(f.Type));data.Append("& ");data.Append(Name(f.Name));data.Append("=");data.Append(storage);data.Append(";\n");}
                        NativeGlobalInitializers.Append(storage);NativeGlobalInitializers.Append(initializer);NativeGlobalInitializers.Append(";\n");
                    }
                    else{if(d.IsExported&&f.IsReadOnly)data.Append("extern ");if(d.IsExported)data.Append("VS_EXPORT ");data.Append(QualifiedType(f.Type,f.IsReadOnly&&!LiteralBaseStorage(d,f)));data.Append(" ");data.Append(Name(f.Name));data.Append(Initializer(f));data.Append(";\n");}
                }continue;}
            if(d.Kind!=IContainer::ContainerKind::Graph && d.Kind!=IContainer::ContainerKind::Struct)continue;
            if(NativeName(d.Declaration).Length())continue;
            TypeInfo builtin;if(TypeInfo::TryBuiltin(d.Name.CStr(),builtin))continue;
            // Full mode drops records whose functions and storage are unreachable.
            bool needed=d.Kind==IContainer::ContainerKind::Struct || !Options.FullyOptimize || (LibraryMode() && !HasExports()) || d.IsExported || (d.Declaration&&d.Declaration->RuntimeTemplateFallback);for(size_t i=0;i<Keep.Count();++i)if(Keep[i] && Programs[i].Owner.Equals(d.Name))needed=true;
            if(!needed)for(const auto& owner:Module.Containers)for(const auto& field:owner.Fields)if(Resolve(field.Type).Name.Equals(d.Name))needed=true;
            if(!needed)continue;
            if(!RecordDefinition(d))return false;
        }
        for(const auto& d:Module.Containers)if(d.Kind==IContainer::ContainerKind::Interface && NativeName(d.Declaration).IsEmpty())
        {if(Closed(d))FormatDefinitions.Append("template<> ");FormatDefinitions.Append("struct ");FormatDefinitions.Append(RecordName(d.Name));FormatDefinitions.Append(" { static const VE_TypeInfo& GetTypeInfo(); static const VE_VTable& GetVTable(){return *GetTypeInfo().VTable;} ");FormatDefinitions.Append(Closed(d)?TemplateBase(d):Name(d.Name));FormatDefinitions.Append("()=delete; };\n");}
        Text globalDeclarations;

        for(const auto& key:DefinedFormats){forwards.Append("struct ");forwards.Append(Name(TypeFormat::SyntheticName(key)));forwards.Append(";\n");}
        for(const auto& record:Module.Containers)if(record.Kind==IContainer::ContainerKind::Library)for(const auto& field:record.Fields){globalDeclarations.Append("extern ");if(record.IsExported)globalDeclarations.Append("VS_EXPORT ");globalDeclarations.Append(QualifiedType(field.Type,field.IsReadOnly));if(Options.EmitNativeModule&&field.IsReadOnly&&field.Declaration&&field.Declaration->Construct)globalDeclarations.Append("&");globalDeclarations.Append(" ");globalDeclarations.Append(Name(field.Name));globalDeclarations.Append(";\n");}
        if(Error.Length())return false;
        VS_CPP_PHASE("layouts");
        Text reflection;if(!EmitReflection(reflection))return false;
        output=Text("// Generated VoidScript C++. No VM dispatch or instruction budget.\n");output.Append(LibraryMode() ? "// Library compilation: all concrete callable functions are retained; no program main.\n" : Options.FullyOptimize ? "// Full optimization: runtime roots and reachable dependencies only.\n" : "// Function optimization: all concrete source functions remain callable.\n");
        output.Append("#include <stdint.h>\n#include <stdlib.h>\n#include <string.h>\n#include <math.h>\n#include <new>\n");
        output.Append("#include \"Core/Reflection/VE_TypeInfo.h\"\n#include \"Core/Reflection/VE_VTable.h\"\n");
        output.Append("#ifndef VS_EXPORT\n#if defined(_WIN32)\n#define VS_EXPORT __declspec(dllexport)\n#else\n#define VS_EXPORT __attribute__((visibility(\"default\")))\n#endif\n#endif\n");
        if(NeedsFormats)output.Append("#include \"Core/Runtime/FormatArray.h\"\n");
        if(NeedsWildcard)output.Append("#include \"Core/Runtime/WildcardValue.h\"\n");
        if(Options.EmitNativeModule)output.Append("#include \"Core/Runtime/NativeModule.h\"\n");
        if(NeedsMemory)output.Append("#include \"Core/Runtime/MemoryHeap.h\"\n");
        if(NeedsValueTemplates||NeedsFormats)output.Append("#include \"Core/Runtime/ValueEquality.h\"\n");
        if(NeedsGraphReferences)output.Append("#include \"Core/Runtime/GraphObjectStorage.h\"\n");
        if(NeedsCallbacks)output.Append("#include \"Core/Runtime/CompiledCallbacks.h\"\n");
        for(const auto& h:Headers)output.Append(h.CStr());
        output.Append("#ifndef VS_DEBUGBREAK\n#if defined(_MSC_VER)\n#define VS_DEBUGBREAK() __debugbreak()\n#else\n#define VS_DEBUGBREAK() __builtin_trap()\n#endif\n#endif\n\nnamespace VoidScriptGenerated\n{\ntemplate<class To, class From> inline To vs_bitcast(const From& value)\n{ static_assert(sizeof(To)==sizeof(From), \"recast requires equal sizes\"); To result; memcpy(&result,&value,sizeof(result)); return result; }\n\n");
        output.Append("template<class T> inline T vs_min(T a,T b) { return (isnan(a)||isnan(b)) ? a+b : a==b ? (signbit(a) ? a : b) : a<b ? a : b; }\ntemplate<class T> inline T vs_max(T a,T b) { return (isnan(a)||isnan(b)) ? a+b : a==b ? (signbit(a) ? b : a) : a>b ? a : b; }\ntemplate<class T> struct vs_native_slot\n{\n    union Storage { T Value; Storage() {} ~Storage() {} } Data;\n    bool Live=false;\n    ~vs_native_slot() { if(Live) Data.Value.~T(); }\n    template<class... A> T& Construct(A&&... args) { if(Live) Data.Value.~T(); new(&Data.Value) T(static_cast<A&&>(args)...); Live=true; return Data.Value; }\n    T& Get() { return Data.Value; }\n};\n\n");
        if(NeedsGraphReferences)output.Append("struct vs_null_graph_t {};\nconstexpr vs_null_graph_t vs_null_graph{};\nstatic VoidScriptRuntime::GraphObjectStorage vs_graph_storage;\ntemplate<class T> const VE_TypeInfo& vs_graph_type();\ntemplate<class T> auto vs_graph_get(const T& object)->typename T::Data*{return VoidScriptRuntime::GraphObjectStorage::Get(object.__Object);}\ntemplate<class T> T vs_graph_retain(const T& source){T object(vs_null_graph);object.__Object=VoidScriptRuntime::GraphObjectStorage::Retain(source.__Object);return object;}\n");
        if(NeedsCallbacks)output.Append("static VoidScriptRuntime::CompiledCallbacks vs_callbacks;\n");
        if(NeedsCallbacks&&NeedsGraphReferences)output.Append("template<class T> struct vs_callback_view{T Value{vs_null_graph};template<class O> explicit vs_callback_view(O object){Value.__Object=object;}~vs_callback_view(){Value.__Object.__Data.__Sharded=nullptr;}};\n");        output.Append("template<class T> auto vs_default_value(int)->decltype(T::__ve_null()){return T::__ve_null();}\ntemplate<class T> T vs_default_value(...){return T{};}\ntemplate<class T, size_t N> using vs_array=T[N];\nstatic inline size_t vs_checked_index(size_t index,size_t count){if(index>=count)abort();return index;}\n");
        if(NeedsMemory)output.Append(
            "static VoidScriptRuntime::MemoryHeap vs_shared_memory_heap;\nvoid vs_bind_memory_heap(VoidScriptRuntime::MemoryHeap* heap) { if(heap) vs_shared_memory_heap=*heap; else vs_shared_memory_heap=VoidScriptRuntime::MemoryHeap(); }\nstatic inline VoidScriptRuntime::MemoryHeap& vs_memory_heap() { return vs_shared_memory_heap; }\n"
            "static inline size_t vs_memory_bytes(uint64_t count,size_t width) { if(!width || count>SIZE_MAX/width) abort(); return static_cast<size_t>(count)*width; }\n"
            "static inline void* vs_memory_span(void* base,size_t offset,size_t bytes) { uintptr_t address=reinterpret_cast<uintptr_t>(base); if((bytes && !base) || offset>UINTPTR_MAX-address || bytes>UINTPTR_MAX-(address+offset) || !vs_memory_heap().Check(base,offset,bytes)) abort(); return reinterpret_cast<void*>(address+offset); }\n");
        if(NeedsWildcard)output.Append("template<class T> static VoidScriptRuntime::WildcardValue vs_make_wildcard(T value,const char* name) { auto identity=TypeInfo::FromName(name); VoidScriptRuntime::WildcardValue::RuntimeTypeInfo type;type.Identity=&identity;type.Size=sizeof(T);type.Alignment=alignof(T);type.TrivialCopy=true; VoidScriptRuntime::WildcardValue result;if(!result.Assign(type,&value,false))abort();return result; }\n");
        if(NeedsValueTemplates)output.Append(
            "template<class T> auto vs_default_construct(void* at,int)->decltype(T::__ve_null(),void()){new(at)T(T::__ve_null());}\n"
            "template<class T> void vs_default_construct(void* at,...){new(at)T{};}\n"
            "template<class T> auto vs_copy_construct(void* at,const T* source,int)->decltype(new(at)T(*source),void()){new(at)T(*source);}\n"
            "template<class T> auto vs_copy_construct(void* at,const T* source,...)->decltype(T::__ve_null(),void()){if(VoidScriptRuntime::GraphObjectStorage::Valid(source->__Object))abort();new(at)T(T::__ve_null());}\n"
            "template<class T> struct vs_source_equality {static void Equles(const T& A,const T& B,bool& value){value=VoidScriptRuntime::ValueEquals(A,B,0);}};\n"
            "template<class T> struct vs_source_copy {static void Copy(T& destination,const T& source){if(&destination==&source)return;alignas(T) unsigned char storage[sizeof(T)];vs_copy_construct<T>(storage,&source,0);auto* next=reinterpret_cast<T*>(storage);destination.~T();new(&destination)T(static_cast<T&&>(*next));next->~T();}};\n"
            "template<class T> struct vs_source_size {static void SizeOf(uint64_t& value){value=sizeof(T);}};\n"
            "template<class T> struct vs_type_lifecycle\n{\n"
            "    static void Make(T& value){value.~T();vs_default_construct<T>(&value,0);}\n    static void Copy(T& destination,const T& source){vs_source_copy<T>::Copy(destination,source);}\n"
            "    static void Destroy(T& value){value.~T();vs_default_construct<T>(&value,0);}\n"
            "    template<class Output> static void Equles(const T& A,const T& B,Output& value){bool result=false;vs_source_equality<T>::Equles(A,B,result);value=result;}\n"
            "    template<class Output> static void Equals(void* A,void* B,Output& value){value=VoidScriptRuntime::ValueEquals(*static_cast<const T*>(A),*static_cast<const T*>(B),0);}\n"
            "    static void SizeOf(uint64_t& value){vs_source_size<T>::SizeOf(value);}\n};\n");
        if(NeedsWildcard)output.Append("using Wildcard=VoidScriptRuntime::WildcardValue;\n");
        output.Append(forwards);output.Append(GraphTypeDeclarations);output.Append(FactoryDeclarations);output.Append(globalDeclarations);output.Append(declarations);output.Append(FormatDefinitions);
        if(NeedsValueTemplates)for(size_t n=0;n<Programs.Count();++n)
        {
            const auto& function=Programs[n];if(!Keep[n]||function.CompilerValueOperation||!function.Name.Equals(Text("Equles"))||function.ReceiverType.Length()||function.Parameters.Count()!=3)continue;
            const auto& A=function.Parameters[0];const auto& B=function.Parameters[1];const auto& result=function.Parameters[2];
            if(!A.IsReference||!B.IsReference||!A.IsReadOnly||!B.IsReadOnly||!result.IsOutput||Resolve(result.Type).Type!=K::Boolean||!Type(A.Type).Equals(Type(B.Type)))continue;
            output.Append("template<> struct vs_source_equality<");output.Append(Type(A.Type));output.Append("> {static void Equles(const ");output.Append(Type(A.Type));output.Append("& A,const ");output.Append(Type(A.Type));output.Append("& B,bool& value){");output.Append(Names[n]);output.Append("(A,B,value);}};\n");
        }
        if(NeedsGraphReferences){output.Append("struct vs_graph_cleanup { ~vs_graph_cleanup(){");if(NeedsCallbacks)output.Append("vs_callbacks.Close();");output.Append("vs_graph_storage.Close();} };\nstatic vs_graph_cleanup vs_cleanup;\n");}output.Append(declarations.CStr());output.Append("\n");
        if(NeedsValueTemplates)for(size_t n=0;n<Programs.Count();++n)
        {
            const auto& f=Programs[n];if(!Keep[n]||f.CompilerValueOperation||f.ReceiverType.Length())continue;
            if(f.Name.Equals(Text("Copy"))&&f.Parameters.Count()==2)
            {
                const auto& target=f.Parameters[0];const auto& source=f.Parameters[1];
                if(!target.IsReference||target.IsReadOnly||!source.IsReference||!source.IsReadOnly||!Type(target.Type).Equals(Type(source.Type))||!f.Owner.Equals(Resolve(target.Type).Name))continue;
                const auto type=Type(target.Type);output.Append("template<> struct vs_source_copy<");output.Append(type);output.Append("> {static void Copy(");output.Append(type);output.Append("& target,const ");output.Append(type);output.Append("& source){");output.Append(Names[n]);output.Append("(target,source);}};\n");
            }
            if(f.Name.Equals(Text("SizeOf"))&&f.Parameters.Count()==1&&f.Parameters[0].IsOutput&&Resolve(f.Parameters[0].Type).Type==K::UnsignedLong)
            {
                TypeInfo owner=TypeInfo::FromName(f.Owner.CStr());owner=Resolve(owner);if(owner.Type==K::Unresolved)continue;
                output.Append("template<> struct vs_source_size<");output.Append(Type(owner));output.Append("> {static void SizeOf(uint64_t& value){");output.Append(Names[n]);output.Append("(value);}};\n");
            }
        }
        output.Append(bodies.CStr());
        for(const auto& d:Module.Containers)if(d.Kind==IContainer::ContainerKind::Graph)
        {
            if(NativeName(d.Declaration).Length())continue;
            bool emitted=false;for(const auto& name:DefinedRecords)if(name.Equals(d.Name))emitted=true;if(!emitted||GenericArray(d))continue;
            output.Append(RecordName(d.Name));output.Append("::");output.Append(PayloadName(d));output.Append("::~");output.Append(PayloadName(d));output.Append("() { ");

            output.Append(" }\n");
        }
        output.Append(FactoryDefinitions);output.Append(reflection);output.Append(data);
        if(Options.EmitNativeModule&&!EmitNativeModule(output))return false;
        output.Append("}\n");
        if(Options.EmitProgramMain && !Options.EmitNativeModule && Module.ProgramEntryOwner.Length())
        {
            size_t main=None;
            for(size_t i=0;i<Programs.Count();++i) if(Keep[i] && Programs[i].Owner.Equals(Module.ProgramEntryOwner) && Programs[i].Name.Equals(Text("main"))) main=i;
            if(main==None) return Fail("Marked program main is missing from native output.");
            output.Append("\nint main()\n{\n    int32_t errorcode=0;\n    VoidScriptGenerated::"); output.Append(Names[main].CStr());
            output.Append("(errorcode);\n    return static_cast<int>(errorcode);\n}\n");
        }
        return true;
    }
};
CppGenerator::Result CppGenerator::Generate(const NodeLowerer::Module& module,const Source& symbols,const Options& options)
{
    const auto& resolvedSymbols=module.ExpandedSource?*module.ExpandedSource:symbols;
    FunctionLookup::CompilationScope lookupScope(resolvedSymbols);
    Backend backend(module,resolvedSymbols,options);Result result;
    if(!backend.Generate(result.Source)){result.Source.Clear();result.Error=backend.Error;return result;}
    for(size_t i=0;i<backend.Keep.Count();++i)if(!module.Functions[i].IsExternal){if(backend.Keep[i])++result.Functions;else ++result.Removed;}
    result.StructuredBranches=backend.StructuredBranches;result.StructuredLoops=backend.StructuredLoops;result.UnstructuredFunctions=backend.UnstructuredFunctions;
    result.Success=true;return result;
}

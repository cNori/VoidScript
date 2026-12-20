#include "WildcardValue.h"
#include "Interpreter.h"
#include "CompositeValue.h"
#include "../ASM/MemoryLayout.h"
#include "../Graph/Variable.h"
#include "../Graph/Containers.h"
#include "../ASM/Validator.h"
#include "../ASM/Optimizer.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <errno.h>
#include <limits.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace VoidScriptRuntime
{
namespace
{
using Text=AssemblyProgram::Text;
using I=AssemblyInstruction;
constexpr size_t None=static_cast<size_t>(-1);
bool Floating(Scalar t) { return t==Scalar::F16 || t==Scalar::F32 || t==Scalar::F64; }
bool Signed(Scalar t) { return t==Scalar::I8 || t==Scalar::I16 || t==Scalar::I32 || t==Scalar::I64; }
uint64_t Mask(Scalar t)
{
    const size_t size=Interpreter::ScalarSize(t);
    return size && size<8 ? (uint64_t(1)<<(size*8))-1 : UINT64_MAX;
}
int64_t Integer(const RegisterWord& v)
{
    uint64_t bits=v.Bits & Mask(v.Type);
    const size_t width=Interpreter::ScalarSize(v.Type)*8;
    if (Signed(v.Type) && width<64 && width && (bits & (uint64_t(1)<<(width-1)))) bits|=~Mask(v.Type);
    int64_t result; memcpy(&result,&bits,8); return result;
}
// IEEE binary16 conversion, including round-to-nearest ties-to-even.
float FromHalf(uint16_t h)
{
    uint32_t sign=uint32_t(h&0x8000)<<16, exp=(h>>10)&31, frac=h&1023, bits;
    if (!exp)
    {
        if (!frac) bits=sign;
        else { int e=-14; while (!(frac&1024)) { frac<<=1; --e; } bits=sign|uint32_t(e+127)<<23|(frac&1023)<<13; }
    }
    else bits=sign|((exp==31 ? 255u : exp+112)<<23)|(frac<<13);
    float result; memcpy(&result,&bits,4); return result;
}
uint16_t ToHalf(float f)
{
    uint32_t b; memcpy(&b,&f,4); const uint32_t sign=(b>>16)&0x8000, mant=b&0x7fffff;
    int exp=int((b>>23)&255)-127+15;
    if (((b>>23)&255)==255) return uint16_t(sign|0x7c00|(mant ? 0x200 : 0));
    if (exp>=31) return uint16_t(sign|0x7c00);
    uint32_t value=mant,shift=13;
    if (exp<=0)
    {
        if (exp< -10) return uint16_t(sign);
        value|=0x800000; shift=uint32_t(14-exp); exp=0;
    }
    uint32_t rounded=value>>shift, remainder=value&((1u<<shift)-1), halfway=1u<<(shift-1);
    if (remainder>halfway || (remainder==halfway && (rounded&1))) ++rounded;
    if (rounded==1024 && exp) { rounded=0; ++exp; }
    return uint16_t(sign|(uint32_t(exp)<<10)|rounded);
}
double Number(const RegisterWord& v)
{
    if (v.Type==Scalar::F64) { double f; memcpy(&f,&v.Bits,8); return f; }
    if (v.Type==Scalar::F32) { float f; const uint32_t bits=uint32_t(v.Bits); memcpy(&f,&bits,4); return f; }
    if (v.Type==Scalar::F16) return FromHalf(uint16_t(v.Bits));
    return Signed(v.Type) ? double(Integer(v)) : double(v.Bits & Mask(v.Type));
}
RegisterWord Real(double value,Scalar type)
{
    RegisterWord result; result.Type=type;
    if (type==Scalar::F64) memcpy(&result.Bits,&value,8);
    else { float f=static_cast<float>(value); if (type==Scalar::F16) result.Bits=ToHalf(f); else memcpy(&result.Bits,&f,4); }
    return result;
}
bool Truth(const RegisterWord& v) { return Floating(v.Type) ? Number(v)!=0 : (v.Bits & Mask(v.Type))!=0; }
void SyncNoOp()
{
#if defined(_MSC_VER)
    __nop();
#elif defined(__i386__) || defined(__x86_64__) || defined(__aarch64__) || defined(__arm__)
    __asm__ __volatile__("nop");
#endif
}
double Nearest(double n)
{
    if (!isfinite(n) || n==0) return n;
    const double low=floor(n), d=n-low;
    double r=d<0.5 ? low : d>0.5 ? low+1 : fmod(low,2)==0 ? low : low+1;
    return r==0 ? copysign(0.0,n) : r;
}
Scalar NativeScalar(const CallParameter& p)
{
    if (p.Pass==Passing::ReferenceResult) return Scalar::Pointer;
    if (!p.NativeType) return p.AssemblyType ? Interpreter::ScalarType(*p.AssemblyType) : Scalar::Unset;
    const auto& layers=p.NativeType->Layers;
    size_t i=0;
    while (i<layers.Count && (layers[i].Type==VE_Reflect::Kind::LValueReference || layers[i].Type==VE_Reflect::Kind::RValueReference || layers[i].Type==VE_Reflect::Kind::Alias)) ++i;
    if (i==layers.Count) return Scalar::Unset;
    const auto kind=layers[i].Type;
    if(kind==VE_Reflect::Kind::Enum)return p.AssemblyType?Interpreter::ScalarType(*p.AssemblyType):Scalar::Unset;
    if (kind==VE_Reflect::Kind::Pointer) return Scalar::Pointer;
    if (kind==VE_Reflect::Kind::Boolean) return Scalar::Boolean;
    if (kind==VE_Reflect::Kind::Float) return p.Size==8 ? Scalar::F64 : p.Size==4 ? Scalar::F32 : p.Size==2 ? Scalar::F16 : Scalar::Opaque;
    const bool sign=kind==VE_Reflect::Kind::Signed;
    if (sign || kind==VE_Reflect::Kind::Unsigned || kind==VE_Reflect::Kind::Enum)
    {
        if (p.Size==1) return sign ? Scalar::I8 : Scalar::U8;
        if (p.Size==2) return sign ? Scalar::I16 : Scalar::U16;
        if (p.Size==4) return sign ? Scalar::I32 : Scalar::U32;
        if (p.Size==8) return sign ? Scalar::I64 : Scalar::U64;
    }
    return Scalar::Opaque;
}
// Literal syntax is parsed once. There is no expression evaluator in the VM.
bool Literal(const char* text,RegisterWord& value)
{
    if (!text || !*text) return false;
    if (!strcmp(text,"null")) { value={0,Scalar::Pointer}; return true; }
    if (!strcmp(text,"true") || !strcmp(text,"false")) { value={uint64_t(!strcmp(text,"true")),Scalar::I32}; return true; }
    if (text[0]=='\'' && text[1])
    {
        size_t i=1; unsigned ch=static_cast<unsigned char>(text[i++]);
        if (ch=='\\')
        {
            switch (text[i++]) { case 'n':ch='\n';break; case 'r':ch='\r';break; case 't':ch='\t';break; case '0':ch=0;break; case '\\':ch='\\';break; case '\'':ch='\'';break; default:return false; }
        }
        if (text[i]!='\'' || text[i+1]) return false;
        value={ch,Scalar::U8}; return true;
    }
    if (!(text[0]>='0' && text[0]<='9') && text[0]!='-' && text[0]!='+') return false;
    const bool hex=(text[0]=='0' && (text[1]=='x' || text[1]=='X')) || ((text[0]=='-' || text[0]=='+') && text[1]=='0' && (text[2]=='x' || text[2]=='X'));
    bool real=false;
    for (const char* p=text;*p;++p) if (*p=='.' || (!hex && (*p=='e' || *p=='E'))) real=true;
    const size_t length=strlen(text);
    if (!hex && length && (text[length-1]=='f' || text[length-1]=='d' || text[length-1]=='h')) real=true;
    if (real)
    {
        char* end=nullptr; errno=0; const double f=VEUtils::ParseDouble(text,&end);
        if (end==text || errno==ERANGE) return false;
        Scalar type=Scalar::F64;
        if (*end=='f' && !end[1]) type=Scalar::F32;
        else if (*end=='h' && !end[1]) type=Scalar::F16;
        else if ((*end=='d' && !end[1]) || !*end) {}
        else return false;
        value=Real(f,type); return true;
    }
    const bool negative=*text=='-'; const char* digits=(*text=='-' || *text=='+') ? text+1 : text;
    int base=10; if (digits[0]=='0' && (digits[1]=='x' || digits[1]=='X')) { base=16; digits+=2; }
    else if (digits[0]=='0' && (digits[1]=='b' || digits[1]=='B') && (digits[2]=='0' || digits[2]=='1')) { base=2; digits+=2; }
    char* end=nullptr; errno=0; uint64_t bits=strtoull(digits,&end,base);
    if (end==digits || errno==ERANGE) return false;
    Scalar type=Scalar::I32;
    if (!strcmp(end,"sb")) type=Scalar::I8;
    else if (!strcmp(end,"b")) type=Scalar::U8;
    else if (!strcmp(end,"s")) type=Scalar::I16;
    else if (!strcmp(end,"us")) type=Scalar::U16;
    else if (!strcmp(end,"i") || !*end) type=(!*end && bits>INT32_MAX) ? (bits<=UINT32_MAX && hex ? Scalar::U32 : Scalar::I64) : Scalar::I32;
    else if (!strcmp(end,"u")) type=Scalar::U32;
    else if (!strcmp(end,"l")) type=Scalar::I64;
    else if (!strcmp(end,"ul")) type=Scalar::U64;
    else return false;
    value={negative ? uint64_t(0)-bits : bits,type}; value.Bits&=Mask(type); return true;
}
size_t Register(const Text& text)
{
    if (text.Length()<2 || text[0]!='r') return None;
    size_t n=0;
    for (size_t i=1;i<text.Length();++i) { if (text[i]<'0' || text[i]>'9' || n>99) return None; n=n*10+size_t(text[i]-'0'); }
    return n<100 ? n : None;
}
}

Scalar Interpreter::ScalarType(const TypeInfo& t)
{
    if (t.IsArray()) return Scalar::Opaque;
    using K=TypeInfo::Kind;
    if(t.Type==K::Enum && t.SymbolId)
        if(const auto* enumeration=dynamic_cast<const EnumDeclaration*>(reinterpret_cast<const IContainer*>(t.SymbolId)))return ScalarType(enumeration->UnderlyingType);
    switch (t.Type)
    {
    case K::Double:return Scalar::F64; case K::Float:return Scalar::F32; case K::Half:return Scalar::F16;
    case K::SignedLong:return Scalar::I64; case K::UnsignedLong:return Scalar::U64;
    case K::SignedInt:return Scalar::I32; case K::UnsignedInt:return Scalar::U32;
    case K::SignedShort:return Scalar::I16; case K::UnsignedShort:case K::CharShort:return Scalar::U16;
    case K::SignedByte:return Scalar::I8; case K::UnsignedByte:case K::CharByte:return Scalar::U8;
    case K::Event:case K::MemoryAddress:return Scalar::Pointer;
    case K::Boolean:return Scalar::Boolean;
    case K::Graph:return Scalar::Opaque;case K::Interface:return Scalar::Pointer;
    default:return t.Name.Equals(Text("bool")) ? Scalar::Boolean : Scalar::Opaque;
    }
}
size_t Interpreter::ScalarSize(Scalar t)
{
    switch (t)
    {
    case Scalar::I8:case Scalar::U8:case Scalar::Boolean:return 1;
    case Scalar::I16:case Scalar::U16:case Scalar::F16:return 2;
    case Scalar::I32:case Scalar::U32:case Scalar::F32:return 4;
    case Scalar::I64:case Scalar::U64:case Scalar::F64:return 8;
    case Scalar::Pointer:return sizeof(void*);
    default:return 0;
    }
}

struct Interpreter::Impl
{
    enum class OperandKind : unsigned char { Invalid, Reg, Cell, Literal, Label, Exec, Discard, Range, Address, Indirect };
    struct Operand
    {
        OperandKind Kind=OperandKind::Invalid;
        size_t Index=0;
        Scalar Hint=Scalar::Unset;
        MemoryRange Range;
        FormatArrayData CallArrayView;
        RegisterWord Constant;
        void* Bytes=nullptr; size_t Size=0;
        size_t Alignment=1;
        void* Allocation=nullptr;
        bool GraphView=false,GraphViewOwner=false,GraphViewWritable=false;uintptr_t GraphIdentity=0;void* IndirectAddress=nullptr;
        ~Operand() { free(Allocation ? Allocation : Bytes); }
    };
    struct Cell
    {
        bool IsGraphRefCount=false;
        bool IsSourceMember=false,IsArrayElement=false,InlineArray=false;size_t MemberOffset=0;
        Operand ElementIndex;Text GraphArrayField,GraphArrayCountField;TypeInfo GraphArrayType;FormatArrayData GraphArrayView;
        bool IsValidity=false,IsWildcardValidity=false,Validity=false,WildcardCopy=false;
        uint64_t GraphCount=0;uintptr_t GraphElementHandle=0;
        Text Name; RuntimeStorage Storage;
        size_t Receiver=None; Text Member; TypeInfo MemberType,ValueType;
        CompositeValue Composite,CompositeCopy;
        void* Copy=nullptr; size_t CopySize=0;
        void* Owned=nullptr; void* CopyAllocation=nullptr;
        ~Cell() { if (WildcardCopy && Copy) static_cast<WildcardValue*>(Copy)->~WildcardValue(); free(Owned); free(CopyAllocation); }
        VE_Reflect::InvokeFn NativeDestroy=nullptr;bool NativeLive=false;
        bool Parameter=false,Output=false,Reference=false;
        const VariableDeclaration* Initializer=nullptr;TypeInfo InitializerType;bool InitializerLive=false;
        const VariableDeclaration* Construction=nullptr;TypeInfo LocalType;bool LocalLive=false;
        void* Argument=nullptr;
        void* RootAddress=nullptr;
    };
    struct Op
    {
        I::TypeKind Kind=I::Invalid;
        Operand* Args=nullptr; size_t Count=0;
        BoundCall Call;
        CallParameter* Signature=nullptr;
        void** Addresses=nullptr;
        Interpreter* Waiting=nullptr;
        ~Op() { delete[] Args; delete[] Signature; delete[] Addresses; }
    };
    const AssemblyProgram* Program=nullptr;
    InterpreterHost Host;
    const CallBindings* Bindings=nullptr;
    Op* Code=nullptr; size_t Count=0;
    Cell* Cells=nullptr; size_t CellCount=0,CellCapacity=0;
    size_t* Parameters=nullptr; size_t ParameterCount=0;
    AssemblyProgram Executable;
    const AssemblyProgram* SourceProgram=nullptr;
    size_t PC=0;
    RegisterWord Regs[100];
    ExecutionState Status=ExecutionState::Ready;
    ExecutionDiagnostic Error;
    bool Invoked=false,Active=false;
    size_t LinkingCall=0,LinkingArgument=0;
    Interpreter* Owner=nullptr;
    ~Impl()
    {
        ClearLocals();delete[] Code; delete[] Parameters;
        delete[] Cells;
    }
    void ClearLocals()
    {
        for(size_t n=CellCount;n>0;--n){auto& cell=Cells[n-1];if(cell.NativeLive){cell.NativeLive=false;if(cell.NativeDestroy)cell.NativeDestroy(cell.Storage.Address,nullptr,nullptr);}if(cell.InitializerLive){cell.InitializerLive=false;if(cell.InitializerType.Format||cell.InitializerType.Type==TypeInfo::Kind::Struct)cell.Composite.Clear();}if(cell.LocalLive){cell.LocalLive=false;if(Host.ReleaseLocal)Host.ReleaseLocal(Host.Context,cell.LocalType,cell.Storage);}}
    }
    bool InitializeLocals()
    {
        ClearLocals();
        for(size_t n=0;n<CellCount;++n)if(Cells[n].Initializer)
        {
            auto& cell=Cells[n];Text error;
            if(cell.InitializerType.Format||cell.InitializerType.Type==TypeInfo::Kind::Struct)
            {if(!cell.Composite.Configure(cell.InitializerType,Host.Symbols,Program->Declaration,error,cell.Initializer->Default.Get(),Host.RuntimeTypes))return Fail(ExecutionError::InvalidType);cell.Storage={cell.Composite.Data(),cell.Composite.Size(),Scalar::Opaque,cell.Initializer->IsConst};}
            else {StateArray array;if(!array.Configure(cell.InitializerType,error)||!array.Initialize(*cell.Initializer->Default,error))return Fail(ExecutionError::InvalidType);memcpy(cell.Storage.Address,array.Data(),array.Size());}
            cell.InitializerLive=true;
        }
        for(size_t n=0;n<CellCount;++n){auto& cell=Cells[n];if(!cell.Construction)continue;
            if(!Host.InitializeLocal || !Host.ReleaseLocal || !Host.InitializeLocal(Host.Context,*cell.Construction,cell.LocalType,cell.Storage))return Fail(ExecutionError::MissingStorage);
            cell.LocalLive=true;}
        return true;
    }
    bool Fail(ExecutionError error,size_t operand=0)
    {
        Error.Error=error; Error.Instruction=PC; Error.Operand=operand;
        if (Program && PC<Program->Origins.Count()) Error.Source=Program->Origins[PC];
        Status=ExecutionState::Failed; return false;
    }
    size_t Label(const Text& text) const
    {
        for (size_t i=0;i<Count;++i) if (Program->Code[i].Kind==I::Label && Program->Code[i].Paramiters[0].ParamiterText.Equals(text)) return i;
        return None;
    }
    size_t FindCell(const Text& text) const
    {
        for (size_t i=0;i<CellCount;++i) if (Cells[i].Name.Equals(text)) return i;
        for (const auto& slot:Program->Slots) if ((slot.IsInput || slot.IsOutput) && slot.Name.Equals(text))
            for (size_t i=0;i<CellCount;++i) if (Cells[i].Name.Equals(slot.SourceName)) return i;
        return None;
    }
    const TypeInfo* Type(const Text& name) const
    {
        for (const auto& p:Program->Parameters) if (p.Name.Equals(name)) return &p.Type;
        for (const auto& s:Program->Slots) if (s.Name.Equals(name)) return &s.Type;
        for (const auto& f:Program->Fields)
        {
            Text full=f.IsGlobal ? f.Name : (Program->ReceiverType.Length() ? Text("this.") : Program->Owner);
            if (!f.IsGlobal) { if (!Program->ReceiverType.Length()) full.Append("."); full.Append(f.Name.CStr()); }
            if (full.Equals(name)) return &f.Type;
        }
        return nullptr;
    }
    size_t AddCell(const Text& name,bool parameter=false,bool output=false,bool reference=false,bool readOnly=false,const TypeInfo* operandType=nullptr)
    {
        if(!parameter)for(const auto& field:Program->Fields)if(field.IsGlobal&&field.Declaration)
        {
            Text qualified=field.Owner;qualified.Append(".");qualified.Append(field.Declaration->Name);
            if(name.Length()>=qualified.Length()&&name.Substring(0,qualified.Length()).Equals(qualified)&&
               (name.Length()==qualified.Length()||name[qualified.Length()]=='.'||name[qualified.Length()]=='['))
            {Text canonical=field.Name;canonical.Append(name.Substring(qualified.Length()));return AddCell(canonical,parameter,output,reference,readOnly,operandType);}
        }
        size_t found=FindCell(name); if (found!=None) return found;
        if (CellCount==CellCapacity) { Fail(ExecutionError::OutOfMemory); return None; }
        Cell& cell=Cells[CellCount]; cell.Name=name;
        const auto* type=Type(name); if (!type) type=operandType;if(type)cell.ValueType=*type;
        if(!parameter)for(const auto& slot:Program->Slots)if(slot.Name.Equals(name) && !slot.IsInput && !slot.IsOutput && slot.Declaration && slot.Declaration->Construct){cell.Construction=slot.Declaration;cell.LocalType=slot.Type;break;}
        if(!parameter)for(const auto& slot:Program->Slots)if(slot.Name.Equals(name)&&!slot.IsInput&&!slot.IsOutput&&slot.Declaration&&slot.Declaration->HasDefault&&slot.Declaration->Default&&(slot.Declaration->Default->IsArray||slot.Declaration->Default->IsGroup)&&(slot.Type.IsArray()||slot.Type.Format||slot.Type.Type==TypeInfo::Kind::Struct)){cell.Initializer=slot.Declaration;cell.InitializerType=slot.Type;break;}
        bool synthetic=false;
        if (!parameter)
        {
            const auto suffix=Text(".IsValid");
            if (name.Length()>suffix.Length() && name.Substring(name.Length()-suffix.Length()).Equals(suffix))
            {
                const auto base=name.Substring(0,name.Length()-suffix.Length()); const auto* baseType=Type(base);
                if (baseType && baseType->Type!=TypeInfo::Kind::Interface)
                {
                    cell.IsValidity=true; cell.Validity=true; synthetic=true;
                    cell.Storage={&cell.Validity,sizeof(bool),Scalar::Boolean,true};
                    if (!baseType->IsArray() && (baseType->IsWildcard() || baseType->Type==TypeInfo::Kind::Graph))
                    {
                        if (baseType->Type==TypeInfo::Kind::Graph && !Host.GraphRefCount) { Fail(ExecutionError::MissingStorage); return None; }
                        size_t receiver=FindCell(base);
                        if (receiver==None)
                        {
                            // Reserve this cell before recursively linking its field.
                            const size_t query=CellCount++; receiver=AddCell(base,false,false,false,false,baseType);
                            if (receiver==None) return None;
                            Cells[query].Receiver=receiver; Cells[query].IsWildcardValidity=baseType->IsWildcard();
                            return query;
                        }
                        cell.Receiver=receiver; cell.IsWildcardValidity=baseType->IsWildcard();
                    }
                }
            }
        }
        if(!parameter && type && name.Length() && name[name.Length()-1]==']')
        {
            size_t open=name.Length();while(open && name[open-1]!='[')--open;
            if(open)
            {
                const auto base=name.Substring(0,open-1),index=name.Substring(open,name.Length()-open-1);
                AssemblyProgram probe=*Program;probe.Code.Clear();probe.Origins.Clear();Text text("load r99,");text.Append(base);text.Append(";");AssemblyInstruction op;
                if(op.TryParshe(text))
                {
                    probe.Code.Add(op);probe.Origins.Add({});AssemblyValidator::Context context;context.Symbols=Host.Symbols;context.Scope=Program->Declaration;
                    if(AssemblyValidator::Resolve(probe,context).Success)
                    {
                        auto arrayType=probe.Code[0].Paramiters[1].DefincionType;TypeInfo backing;Text arrayField,countField;
                        const bool graphArray=MemoryLayout::GraphArray(arrayType,Host.Symbols,Program->Declaration,backing,arrayField,&countField);
                        if(arrayType.IsArray() || graphArray)
                        {
                            const size_t current=CellCount++;const size_t receiver=AddCell(base,false,false,false,false,&arrayType);if(receiver==None)return None;
                            MemoryLayout::Info layout;if(!MemoryLayout::Get(*type,Host.Symbols,Program->Declaration,layout))return None;
                            auto& element=Cells[current];element.IsArrayElement=true;element.InlineArray=!arrayType.Format && !graphArray;element.GraphArrayField=arrayField;element.GraphArrayCountField=countField;element.GraphArrayType=backing;element.Receiver=receiver;element.MemberType=*type;element.Storage={nullptr,layout.Size,type->Type==TypeInfo::Kind::Graph?Scalar::Opaque:Interpreter::ScalarType(layout.Primitive),readOnly};
                            I::Paramiter indexOperand;indexOperand.ParamiterText=index;indexOperand.DefincionType=TypeInfo::FromName("ulong");
                            if(!ParseOperand(element.ElementIndex,indexOperand))return None;return current;
                        }
                    }
                }
            }
        }
        if(!synthetic && !parameter && Host.Symbols)
        {
            for(size_t split=name.Length();split>0;--split)if(name[split-1]=='.')
            {
                const Text receiverName=name.Substring(0,split-1),member=name.Substring(split);
                const auto* receiverType=Type(receiverName);TypeInfo nestedType;
                if(!receiverType)
                {
                    const size_t existing=FindCell(receiverName);
                    if(existing!=None && Cells[existing].MemberType.Name.Length()){nestedType=Cells[existing].MemberType;receiverType=&nestedType;}
                    else
                    {
                        // Resolve a nested base from its own member metadata.
                        AssemblyProgram probe=*Program;AssemblyInstruction op;Text text("load r99,");text.Append(receiverName);text.Append(";");
                        if(op.TryParshe(text)){probe.Code.Clear();probe.Code.Add(op);probe.Origins.Clear();probe.Origins.Add({});AssemblyValidator::Context context;context.Symbols=Host.Symbols;context.Scope=Program->Declaration;
                        auto resolved=AssemblyValidator::Resolve(probe,context);if(resolved.Success){nestedType=probe.Code[0].Paramiters[1].DefincionType;receiverType=&nestedType;}}
                    }
                }
                if(receiverType && receiverType->IsWildcard() && member.Equals(Text("IsValid")))
                {
                    const size_t current=CellCount++;const size_t receiver=AddCell(receiverName,false,false,false,false,receiverType);if(receiver==None)return None;
                    auto& query=Cells[current];query.IsValidity=true;query.IsWildcardValidity=true;query.Receiver=receiver;query.Storage={&query.Validity,sizeof(bool),Scalar::Boolean,true};return current;
                }
                TypeInfo graphBacking;Text graphBackingField;
                const bool graphArray=receiverType && (member.Equals(Text("Count"))||member.Equals(Text("Data"))) && MemoryLayout::GraphArray(*receiverType,Host.Symbols,Program->Declaration,graphBacking,graphBackingField);
                if(graphArray)
                {
                    const size_t current=CellCount++;const size_t receiver=AddCell(receiverName,false,false,false,false,receiverType);if(receiver==None)return None;
                    auto& field=Cells[current];field.Receiver=receiver;field.Member=member;field.MemberType=TypeInfo::FromName(member.Equals(Text("Data"))?"MemoryAddress":"ulong");
                    if(!Host.ResolveMember || !Host.ResolveMember(Host.Context,nullptr,member.CStr(),&field.MemberType,field.Storage))return None;field.Storage.ReadOnly=readOnly;return current;
                }
                if(receiverType&&receiverType->Type==TypeInfo::Kind::Graph&&!receiverType->IsArray()&&!receiverType->Format)
                {
                    const size_t current=CellCount++;const size_t receiver=AddCell(receiverName,false,false,false,false,receiverType);if(receiver==None)return None;
                    auto& field=Cells[current];field.Receiver=receiver;field.Member=member;if(type)field.MemberType=*type;
                    if(member.Equals(Text("RefCount"))){if(!Host.GraphRefCount)return None;field.IsGraphRefCount=true;field.Storage={&field.GraphCount,sizeof(uint64_t),Scalar::U64,true};return current;}
                    if(member.Equals(Text("IsValid"))){if(!Host.GraphRefCount)return None;field.IsValidity=true;field.Storage={&field.Validity,sizeof(bool),Scalar::Boolean,true};return current;}
                    if(!Host.ResolveMember||!Host.ResolveMember(Host.Context,nullptr,member.CStr(),type,field.Storage))return None;field.Storage.ReadOnly=readOnly;return current;
                }
                if(!receiverType || (!graphArray && !receiverType->Format && receiverType->Type!=TypeInfo::Kind::Struct))continue;
                TypeInfo fieldType;size_t offset=0;
                if(!MemoryLayout::Member(graphArray?graphBacking:*receiverType,member,Host.Symbols,Program->Declaration,fieldType,offset))continue;
                const size_t current=CellCount++;
                const size_t receiver=AddCell(receiverName,false,false,false,false,receiverType);if(receiver==None)return None;
                MemoryLayout::Info layout;if(!MemoryLayout::Get(fieldType,Host.Symbols,Program->Declaration,layout))return None;
                auto& field=Cells[current];field.IsSourceMember=true;field.Receiver=receiver;field.MemberType=fieldType;field.MemberOffset=offset;field.GraphArrayField=graphBackingField;field.GraphArrayType=graphBacking;
                field.Storage={nullptr,layout.Size,Interpreter::ScalarType(layout.Primitive),readOnly};return current;
            }
        }
        if (!synthetic && !parameter && (Host.ResolveMember || Host.GraphRefCount))
        {
            for (size_t split=name.Length();split>0;--split) if (name[split-1]=='.')
            {
                const Text receiverName=name.Substring(0,split-1);
                const size_t receiver=FindCell(receiverName);
                const auto* receiverType=Type(receiverName);
                if (receiver==None || !receiverType || (receiverType->Type!=TypeInfo::Kind::Graph && receiverType->Type!=TypeInfo::Kind::Interface)) continue;
                cell.Receiver=receiver; cell.Member=name.Substring(split);
                if (type) cell.MemberType=*type;
                if (receiverType->Type==TypeInfo::Kind::Graph && !receiverType->IsArray() && cell.Member.Equals(Text("RefCount")))
                {
                    if(!Host.GraphRefCount) { Fail(ExecutionError::MissingStorage); return None; }
                    cell.IsGraphRefCount=true; cell.Storage={&cell.GraphCount,sizeof(uint64_t),Scalar::U64,true}; break;
                }
                if (!Host.ResolveMember || !Host.ResolveMember(Host.Context,nullptr,cell.Member.CStr(),type,cell.Storage))
                { Fail(ExecutionError::MissingStorage); return None; }
                break;
            }
        }
        if (!synthetic && cell.Receiver==None && !(Host.Resolve && Host.Resolve(Host.Context,name.CStr(),type,cell.Storage)))
        {
            if(type && type->Type!=TypeInfo::Kind::Enum && type->NativeSymbol && parameter && reference)
                cell.Storage={nullptr,type->NativeSize,Scalar::Opaque,readOnly};
            else if(type && !type->NativeRequiresLifetime && (type->Format||type->Type==TypeInfo::Kind::Struct||type->Type==TypeInfo::Kind::Graph||type->IsWildcard()))
            {
                Text error;if(!cell.Composite.Configure(*type,Host.Symbols,Program->Declaration,error,nullptr,Host.RuntimeTypes)){Fail(ExecutionError::InvalidType);return None;}
                cell.Storage={cell.Composite.Data(),cell.Composite.Size(),Scalar::Opaque,readOnly};
            }
            else if(type && type->IsArray())
            {
                MemoryLayout::Info layout;if(!MemoryLayout::Get(*type,Host.Symbols,Program->Declaration,layout)){Fail(ExecutionError::InvalidType);return None;}
                cell.Owned=calloc(1,layout.Size);if(!cell.Owned){Fail(ExecutionError::OutOfMemory);return None;}cell.Storage={cell.Owned,layout.Size,Scalar::Opaque,readOnly};
            }
            else if(type && type->Type!=TypeInfo::Kind::Enum && !type->IsArray() && type->NativeSize && type->NativeAlignment && !(type->NativeAlignment&(type->NativeAlignment-1)))
            {
                if(type->NativeSize>SIZE_MAX-type->NativeAlignment) { Fail(ExecutionError::OutOfMemory); return None; }
                cell.Owned=calloc(1,type->NativeSize+type->NativeAlignment-1);
                if(!cell.Owned) { Fail(ExecutionError::OutOfMemory); return None; }
                const uintptr_t address=(reinterpret_cast<uintptr_t>(cell.Owned)+type->NativeAlignment-1)&~(uintptr_t(type->NativeAlignment)-1);
                cell.Storage={reinterpret_cast<void*>(address),type->NativeSize,Scalar::Opaque,readOnly};
                if(type->NativeRequiresLifetime && Host.Symbols)
                {
                    const auto visit=[&](auto&& recurse,const Source::Anchor& anchor)->void{const auto* record=dynamic_cast<const IContainer*>(anchor.Get());if(!record)return;const auto* native=static_cast<const VE_Reflect::Type*>(record->NativeDescriptor);if(native&&native->Symbol==type->NativeSymbol)for(const auto* function:native->Functions)if(function->Kind==VE_Reflect::FunctionKind::Destructor&&function->Invoke)cell.NativeDestroy=function->Invoke;for(const auto& child:record->Declarations)recurse(recurse,child);};
                    for(const auto& anchor:Host.Symbols->Anchors)visit(visit,anchor);
                    if(!cell.NativeDestroy){Fail(ExecutionError::InvalidType);return None;}
                }
            }
            else
            {
                bool addressTaken=false;
                for(const auto& slot:Program->Slots)if(slot.Name.Equals(name) && slot.IsAddressTaken)addressTaken=true;
                if(type && (addressTaken || (!parameter && type->Type==TypeInfo::Kind::Enum)) && Interpreter::ScalarSize(Interpreter::ScalarType(*type)))
                {
                    const size_t width=Interpreter::ScalarSize(Interpreter::ScalarType(*type));cell.Owned=calloc(1,width);
                    if(!cell.Owned){Fail(ExecutionError::OutOfMemory);return None;}
                    cell.Storage={cell.Owned,width,Interpreter::ScalarType(*type),false};
                }
                else
                {
                if (!parameter || !type) { Fail(ExecutionError::MissingStorage); return None; }
                cell.Storage.Type=Interpreter::ScalarType(*type); cell.Storage.Size=Interpreter::ScalarSize(cell.Storage.Type);
                if (type->IsWildcard() && !type->IsArray())
                    cell.Storage={nullptr,sizeof(WildcardValue),Scalar::Opaque,readOnly};
                if (!cell.Storage.Size) { Fail(ExecutionError::InvalidType); return None; }
                }
            }
        }
        if (!cell.Storage.Size || (cell.Storage.Type!=Scalar::Opaque && cell.Storage.Type!=Scalar::Unset && cell.Storage.Size<Interpreter::ScalarSize(cell.Storage.Type)))
        { Fail(ExecutionError::InvalidType); return None; }
        if (cell.Storage.Type==Scalar::Unset && type) cell.Storage.Type=Interpreter::ScalarType(*type);
        // Host capacity may exceed the object's size. Value copies and memory
        // payloads use the type's width, not the available backing capacity.
        const size_t scalarSize=Interpreter::ScalarSize(cell.Storage.Type);
        if (scalarSize) cell.Storage.Size=scalarSize;
        // Managed out values use the caller's constructed storage, as native out T& does.
        if(parameter&&output&&type&&(type->IsWildcard()||type->Type==TypeInfo::Kind::Graph))reference=true;
        cell.Parameter=parameter; cell.Output=output; cell.Reference=reference;
        if (parameter)
        {
            if (output && !readOnly && cell.Storage.ReadOnly) { Fail(ExecutionError::ReadOnlyStorage); return None; }
            const size_t alignment=type && type->NativeAlignment ? type->NativeAlignment : alignof(uint64_t);
            if(cell.Storage.Size>SIZE_MAX-alignment) { Fail(ExecutionError::OutOfMemory); return None; }
            if(type && (type->Format||type->Type==TypeInfo::Kind::Struct||type->Type==TypeInfo::Kind::Graph||type->IsWildcard()) && !(type->NativeSymbol && reference))
            {
                Text error;if(!cell.CompositeCopy.Configure(*type,Host.Symbols,Program->Declaration,error,nullptr,Host.RuntimeTypes)){Fail(ExecutionError::InvalidType);return None;}
                cell.Copy=cell.CompositeCopy.Data();cell.CopySize=cell.CompositeCopy.Size();
            }
            else
            {cell.CopyAllocation=calloc(1,cell.Storage.Size+alignment-1); cell.CopySize=cell.Storage.Size;}
            if(cell.CopyAllocation)cell.Copy=reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(cell.CopyAllocation)+alignment-1)&~(uintptr_t(alignment)-1));
            if (!cell.Copy) { Fail(ExecutionError::OutOfMemory); return None; }
            if (type && type->IsWildcard() && !type->IsArray())
            {
                if (!reference || cell.Storage.Size!=sizeof(WildcardValue)) { Fail(ExecutionError::InvalidType); return None; }
                new(cell.Copy) WildcardValue(); cell.WildcardCopy=true;
            }
            if (!cell.Storage.Address) cell.Storage.Address=cell.Copy;
            for (const auto& p:Program->Parameters) if (p.Name.Equals(name) && p.HasDefault && cell.Storage.Address==cell.Copy)
            {
                RegisterWord value;
                if (!Literal(p.Default.CStr(),value) || (value.Type!=cell.Storage.Type && !(cell.Storage.Type==Scalar::Boolean && value.Type==Scalar::I32)))
                { free(cell.CopyAllocation); cell.CopyAllocation=nullptr; cell.Copy=nullptr; Fail(ExecutionError::InvalidType); return None; }
                memcpy(cell.Copy,&value.Bits,cell.CopySize);
            }
            // Copies of input values may be edited; const marks readonly input.
            cell.Storage.ReadOnly=reference ? (cell.Storage.ReadOnly || readOnly) : readOnly;
            Parameters[ParameterCount++]=CellCount;
        }
        else for (const auto& field:Program->Fields) if (field.IsReadOnly)
        {
            Text full=field.IsGlobal ? field.Name : (Program->ReceiverType.Length() ? Text("this.") : Program->Owner);
            if (!field.IsGlobal) { if (!Program->ReceiverType.Length()) full.Append("."); full.Append(field.Name.CStr()); }
            if (name.Equals(full)) cell.Storage.ReadOnly=true;
        }
        if (!cell.Storage.Address && cell.Receiver==None) { free(cell.CopyAllocation); cell.CopyAllocation=nullptr; cell.Copy=nullptr; Fail(ExecutionError::MissingStorage); return None; }
        cell.RootAddress=cell.Storage.Address;
        return CellCount++;
    }
    RuntimeStorage Storage(Operand& p)
    {
        if(p.Kind==OperandKind::Indirect)
        {
            const auto& address=Regs[p.Range.End.Register];
            if(address.Type!=Scalar::Pointer)return {};
            auto* pointer=reinterpret_cast<void*>(static_cast<uintptr_t>(address.Bits));
            if(!pointer || uintptr_t(pointer)>UINTPTR_MAX-p.Size || !Host.Memory->Check(pointer,0,p.Size) || uintptr_t(pointer)%p.Alignment)return {};
            p.IndirectAddress=pointer;
            if(p.GraphView){if(!Host.GraphElementIdentity||!Host.GraphElementIdentity(Host.Context,pointer,p.GraphIdentity))return {};return {&p.GraphIdentity,sizeof(uintptr_t),Scalar::Pointer,false};}
            return {pointer,p.Size,p.Hint,false};
        }
        if (p.Kind==OperandKind::Reg) return {&Regs[p.Index].Bits,8,Regs[p.Index].Type,false};
        if (p.Kind==OperandKind::Cell)
        {
            auto& cell=Cells[p.Index];
            if (cell.Receiver!=None)
            {
                Operand parent;parent.Kind=OperandKind::Cell;parent.Index=cell.Receiver;
                const auto receiver=Storage(parent);
                if(cell.IsArrayElement)
                {
                    RuntimeStorage arrayStorage=receiver;
                    if(!cell.GraphArrayField.IsEmpty())
                    {
                        uintptr_t identity=0;if(!receiver.Address || receiver.Size!=sizeof(GraphLifetime::Reference) || !Host.ResolveMember)return {};identity=static_cast<const GraphLifetime::Reference*>(receiver.Address)->Identity();
                        RuntimeStorage pointerStorage,countStorage;TypeInfo pointerType=TypeInfo::FromName("MemoryAddress"),countType=TypeInfo::FromName("ulong");
                        if(!identity || !Host.ResolveMember(Host.Context,reinterpret_cast<void*>(identity),cell.GraphArrayField.CStr(),&pointerType,pointerStorage) || !Host.ResolveMember(Host.Context,reinterpret_cast<void*>(identity),cell.GraphArrayCountField.CStr(),&countType,countStorage))return {};
                        if(!pointerStorage.Address||!countStorage.Address)return {};memcpy(&cell.GraphArrayView.Data,pointerStorage.Address,sizeof(void*));uint64_t count=0;memcpy(&count,countStorage.Address,sizeof(count));if(count>SIZE_MAX)return {};cell.GraphArrayView.Count=size_t(count);
                        arrayStorage={&cell.GraphArrayView,sizeof(FormatArrayData),Scalar::Opaque,receiver.ReadOnly};
                    }
                    if(!arrayStorage.Address)return {};RegisterWord index;if(!Read(cell.ElementIndex,index))return {};
                    void* data=arrayStorage.Address;size_t count=arrayStorage.Size/cell.Storage.Size;
                    if(!cell.InlineArray){if(arrayStorage.Size!=sizeof(FormatArrayData))return {};const auto& array=*static_cast<const FormatArrayData*>(arrayStorage.Address);data=array.Data;count=array.Count;}
                    if(index.Bits>=count || !data)return {};auto result=cell.Storage;result.Address=static_cast<char*>(data)+size_t(index.Bits)*result.Size;result.ReadOnly=result.ReadOnly||receiver.ReadOnly;
                    return result;
                }
                if(cell.IsSourceMember)
                {
                    RuntimeStorage backing=receiver;
                    if(!cell.GraphArrayField.IsEmpty())
                    {
                        uintptr_t identity=0;if(!receiver.Address || receiver.Size!=sizeof(GraphLifetime::Reference) || !Host.ResolveMember)return {};identity=static_cast<const GraphLifetime::Reference*>(receiver.Address)->Identity();
                        if(!identity || !Host.ResolveMember(Host.Context,reinterpret_cast<void*>(identity),cell.GraphArrayField.CStr(),&cell.GraphArrayType,backing))return {};
                    }
                    if(!backing.Address || cell.MemberOffset>backing.Size || cell.Storage.Size>backing.Size-cell.MemberOffset)return {};
                    auto member=cell.Storage;member.Address=static_cast<unsigned char*>(backing.Address)+cell.MemberOffset;member.ReadOnly=member.ReadOnly||receiver.ReadOnly;return member;
                }
                if (cell.IsValidity)
                {
                    if (cell.IsWildcardValidity)
                    {
                        if (!receiver.Address || receiver.Size!=sizeof(WildcardValue)) return {};
                        cell.Validity=static_cast<const WildcardValue*>(receiver.Address)->IsValid();
                    }
                    else
                    {
                        uintptr_t identity=0; uint64_t count=0;
                        if (!receiver.Address || receiver.Size!=sizeof(GraphLifetime::Reference) || !Host.GraphRefCount) return {};
                        identity=static_cast<const GraphLifetime::Reference*>(receiver.Address)->Identity();
                        if (!Host.GraphRefCount(Host.Context,identity,count)) return {};
                        cell.Validity=count>0;
                    }
                    return {&cell.Validity,sizeof(bool),Scalar::Boolean,true};
                }
                void* object=nullptr;
                if (!receiver.Address || receiver.Size!=sizeof(GraphLifetime::Reference)) return {};
                object=reinterpret_cast<void*>(static_cast<const GraphLifetime::Reference*>(receiver.Address)->Identity());
                RuntimeStorage member;
                if(cell.IsGraphRefCount)
                {
                    if(!Host.GraphRefCount || !Host.GraphRefCount(Host.Context,reinterpret_cast<uintptr_t>(object),cell.GraphCount)) return {};
                    return {&cell.GraphCount,sizeof(uint64_t),Scalar::U64,true};
                }
                if (!object || !Host.ResolveMember || !Host.ResolveMember(Host.Context,object,cell.Member.CStr(),&cell.MemberType,member)) return {};
                if (member.Type!=cell.Storage.Type || member.Size<cell.Storage.Size) return {};
                member.ReadOnly=member.ReadOnly || cell.Storage.ReadOnly;
                return member;
            }
            return cell.Storage;
        }
        if (p.Kind==OperandKind::Literal) return {p.Bytes ? p.Bytes : &p.Constant.Bits,p.Size ? p.Size : Interpreter::ScalarSize(p.Constant.Type),p.Bytes ? Scalar::Opaque : p.Constant.Type,true};
        if (p.Kind==OperandKind::Discard) return {p.Bytes ? p.Bytes : &p.Constant.Bits,p.Bytes ? p.Size : 8,p.Hint,false};
        return {};
    }
    RuntimeStorage Payload(Operand& p)
    {
        auto value=Storage(p);
        if (p.Kind==OperandKind::Reg) value.Size=Interpreter::ScalarSize(value.Type);
        return value;
    }
    bool ParseOperand(Operand& out,const I::Paramiter& p)
    {
        const Text& text=p.ParamiterText;
        if(p.IsIndirect || p.Operand==I::OperandKind::MemoryRange || (p.Operand==I::OperandKind::Unresolved && I::ClassifySyntax(text)==I::SyntaxKind::MemoryRange))
        {
            if(!MemoryRange::Parse(text,out.Range))return Fail(ExecutionError::InvalidOperand);
            TypeInfo type=p.TypeResolved?p.DefincionType:TypeInfo::FromName(out.Range.TypeName.CStr());MemoryLayout::Info layout;
            if(!MemoryLayout::Get(type,Host.Symbols,Program->Declaration,layout))return Fail(ExecutionError::InvalidType);
            if(Host.Symbols)out.Range.TypeName=FunctionLookup(*Host.Symbols,Program->Declaration).ResolveType(type).Name;
            out.Kind=p.IsIndirect ? OperandKind::Indirect : OperandKind::Range;out.GraphView=false;out.Alignment=layout.Alignment;out.Size=layout.Size;out.Hint=Interpreter::ScalarType(layout.Primitive);return true;
        }
        if(p.IsAddress)
        {
            const size_t cell=AddCell(p.AddressSource,false,false,false,false,&p.AddressType);
            if(cell==None)return false;out.Kind=OperandKind::Address;out.Index=cell;return true;
        }
        const size_t reg=Register(text);
        if (reg!=None) { out.Kind=OperandKind::Reg; out.Index=reg; out.Hint=Interpreter::ScalarType(p.DefincionType); if (out.Hint==Scalar::Opaque) out.Hint=Scalar::Unset; return true; }
        if (text.Length()>1 && text[0]=='r' && text[1]>='0' && text[1]<='9')
        { bool digits=true; for (size_t i=2;i<text.Length();++i) if (text[i]<'0' || text[i]>'9') digits=false; if (digits) return Fail(ExecutionError::InvalidOperand); }
        if (text.Equals(Text("_"))) { out.Kind=OperandKind::Discard; return true; }
        uint64_t enumBits;if(AssemblyValidator::TryEnumValue(p,enumBits)){out.Kind=OperandKind::Literal;out.Constant={enumBits,Interpreter::ScalarType(p.DefincionType)};return true;}
        if (Literal(text.CStr(),out.Constant)) { out.Kind=OperandKind::Literal; return true; }
        if (text.Length()>=2 && text[0]=='[' && text[text.Length()-1]==']')
        {
            // Flat fixed-size payloads are useful for select and raw memory ops.
            // Nested aggregates are supplied as host storage with a known layout.
            size_t begin=1,elements=0,bytes=0; Scalar kind=Scalar::Unset;
            out.Bytes=malloc(text.Length()*8); if (!out.Bytes) return Fail(ExecutionError::OutOfMemory);
            for (size_t i=1;i<text.Length();++i) if (text[i]==',' || i==text.Length()-1)
            {
                Text item=text.Substring(begin,i-begin); while (item.Length() && (item[0]==' ' || item[0]=='\t')) item=item.Substring(1,item.Length()-1);
                while (item.Length() && (item[item.Length()-1]==' ' || item[item.Length()-1]=='\t')) item=item.Substring(0,item.Length()-1);
                RegisterWord value; if (!Literal(item.CStr(),value) || (kind!=Scalar::Unset && kind!=value.Type)) return Fail(ExecutionError::InvalidOperand);
                kind=value.Type; const size_t size=Interpreter::ScalarSize(kind); memcpy(static_cast<unsigned char*>(out.Bytes)+bytes,&value.Bits,size);
                bytes+=size; ++elements; begin=i+1;
            }
            if (!elements) return Fail(ExecutionError::InvalidOperand);
            out.Kind=OperandKind::Literal; out.Size=bytes; out.Hint=kind; return true;
        }
        if (Label(text)!=None) return Fail(ExecutionError::LabelAsValue);
        // A type operand provides a zero-filled, fixed-size memory payload.
        TypeInfo builtin;
        if (TypeInfo::TryBuiltin(text.CStr(),builtin))
        {
            out.Constant={0,Interpreter::ScalarType(builtin)}; out.Kind=OperandKind::Literal; return true;
        }
        const size_t cell=AddCell(text,false,false,false,false,&p.DefincionType); if (cell==None) return false;
        out.Kind=OperandKind::Cell; out.Index=cell;
        const auto* type=Type(text);
        if (type && type->IsArray())
        {
            bool flat=true; for (size_t i=1;i<type->ArrayShape.Length();++i) if (type->ArrayShape[i]=='[') flat=false;
            if (flat) { TypeInfo element=*type; element.ArrayShape.Clear(); out.Hint=Interpreter::ScalarType(element); }
        }
        return true;
    }
    bool Read(Operand& p,RegisterWord& value)
    {
        if (p.Kind==OperandKind::Reg)
        { value=Regs[p.Index]; if (value.Type==Scalar::Unset) return Fail(ExecutionError::UninitializedRegister); if (value.Type==Scalar::Boolean) value={uint64_t((value.Bits&255)!=0),Scalar::I32}; return true; }
        if(p.Kind==OperandKind::Address)
        { Operand base;base.Kind=OperandKind::Cell;base.Index=p.Index;const auto storage=Storage(base);if(!storage.Address)return Fail(ExecutionError::MissingStorage);value={uint64_t(reinterpret_cast<uintptr_t>(storage.Address)),Scalar::Pointer};return true; }
        if (p.Kind==OperandKind::Literal && !p.Bytes) { value=p.Constant; return true; }
        const RuntimeStorage s=Storage(p); const size_t size=Interpreter::ScalarSize(s.Type);
        if (!size || !s.Address || s.Size<size) return Fail(ExecutionError::InvalidType);
        value={0,s.Type}; memcpy(&value.Bits,s.Address,size);
        if (s.Type==Scalar::Boolean) value={uint64_t(value.Bits!=0),Scalar::I32};
        return true;
    }
    bool Write(Operand& p,const RegisterWord& value)
    {
        if (p.Kind==OperandKind::Reg) { Regs[p.Index]=value; Regs[p.Index].Bits&=Mask(value.Type); return true; }
        if (p.Kind==OperandKind::Discard) return true;
        RuntimeStorage s=Storage(p);
        if (s.ReadOnly) return Fail(ExecutionError::ReadOnlyStorage);
        const size_t size=Interpreter::ScalarSize(s.Type);
        if (!s.Address || !size || s.Size<size) return Fail(ExecutionError::InvalidType);
        if ((s.Type==Scalar::Pointer)!=(value.Type==Scalar::Pointer)) return Fail(ExecutionError::TypeMismatch);
        const bool compatible=s.Type==value.Type || (s.Type!=Scalar::Pointer && value.Type!=Scalar::Pointer && !Floating(s.Type) && !Floating(value.Type) && size==Interpreter::ScalarSize(value.Type));
        if (!compatible && s.Type!=Scalar::Boolean) return Fail(ExecutionError::TypeMismatch);
        if (s.Type==Scalar::Boolean) { const unsigned char b=Truth(value) ? 1 : 0; memcpy(s.Address,&b,1); }
        else memcpy(s.Address,&value.Bits,size);
        return true;
    }
    // Fixed scalar arrays retain inline storage. Specialized array parameters
    // use descriptors; borrow the same elements for the duration of a readonly call.
    bool ArrayArgument(Operand& arg,const CallParameter& expected,RuntimeStorage& storage)
    {
        if(arg.Kind!=OperandKind::Cell || !expected.AssemblyType || !expected.AssemblyType->Format)return true;
        const auto& actual=Cells[arg.Index].ValueType;const auto& format=*expected.AssemblyType->Format;
        if(actual.Format || !actual.IsArray() || format.Nodes[format.Root].Form!=TypeFormat::Kind::Array)return true;
        if(expected.Writable)return false; // A borrowed descriptor cannot replace inline storage.
        MemoryRange range;Text spelling=actual.Name;spelling.Append(actual.ArrayShape);
        if(!MemoryRange::Parse(spelling,range)||range.ExplicitStart||range.End.IsRegister||range.End.Value>SIZE_MAX)return false;
        TypeInfo element=actual;element.ArrayShape.Clear();MemoryLayout::Info layout;
        if(!MemoryLayout::Get(element,Host.Symbols,Program->Declaration,layout)||!layout.Size||range.End.Value>SIZE_MAX/layout.Size||storage.Size<size_t(range.End.Value)*layout.Size)return false;
        arg.CallArrayView={storage.Address,size_t(range.End.Value)};
        storage={&arg.CallArrayView,sizeof(FormatArrayData),Scalar::Opaque,true};return true;
    }
    static bool ResolveCall(void* context,const char*,const CallParameter& expected,CallStorage& out)
    {
        auto& self=*static_cast<Impl*>(context); auto& op=self.Code[self.LinkingCall];
        const size_t n=self.LinkingArgument++; if (n+1>=op.Count) return false;
        auto& arg=op.Args[n+1]; op.Signature[n]=expected;
        if (arg.Kind==OperandKind::Discard && !expected.Discardable) return false;
        const Scalar expectedType=NativeScalar(expected);
        if (expectedType!=Scalar::Unset) arg.Hint=expectedType;
        if (arg.Kind==OperandKind::Discard && (expected.Size>8 || expected.Alignment>alignof(uint64_t)))
        {
            if(!expected.Alignment || expected.Alignment&(expected.Alignment-1) || expected.Size>SIZE_MAX-expected.Alignment) return false;
            arg.Allocation=calloc(1,expected.Size+expected.Alignment-1); if(!arg.Allocation) return false;
            arg.Bytes=reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(arg.Allocation)+expected.Alignment-1)&~(uintptr_t(expected.Alignment)-1));
            arg.Size=expected.Size;
        }
        RuntimeStorage storage;
        if(arg.Kind==OperandKind::Indirect || (arg.Kind==OperandKind::Cell&&self.Cells[arg.Index].Receiver!=None))
        {
            // Bind validates shape; dynamic indices/receivers only exist at execution.
            if(!expected.Alignment || expected.Size>SIZE_MAX-expected.Alignment)return false;
            if(!arg.Allocation){arg.Allocation=calloc(1,expected.Size+expected.Alignment-1);if(!arg.Allocation)return false;arg.Bytes=reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(arg.Allocation)+expected.Alignment-1)&~(uintptr_t(expected.Alignment)-1));}
            storage=arg.Kind==OperandKind::Indirect ? RuntimeStorage{arg.Bytes,arg.GraphView?sizeof(uintptr_t):arg.Size,arg.GraphView?Scalar::Pointer:arg.Hint,false} : self.Cells[arg.Index].Storage;storage.Address=arg.Bytes;
        }
        else storage=self.Storage(arg);
        if (arg.Kind==OperandKind::Literal && !arg.Bytes && expectedType!=Scalar::Unset)
        {
            const auto actual=arg.Constant.Type;
            if (actual!=expectedType && !(actual==Scalar::I32 && expectedType==Scalar::Boolean && arg.Constant.Bits<=1)) return false;
            storage=self.Storage(arg); // Literals cannot be native outputs.
        }
        if (expectedType!=Scalar::Unset && storage.Type!=Scalar::Unset && storage.Type!=expectedType &&
            !(arg.Kind==OperandKind::Reg) && !(storage.Type==Scalar::I32 && expectedType==Scalar::Boolean)) return false;
        if(!self.ArrayArgument(arg,expected,storage))return false;out={storage.Address,storage.Size,storage.ReadOnly}; return out.Address!=nullptr;
    }
    static TypeInfo ValueType(Scalar type)
    {
        const char* name=nullptr;
        switch (type)
        {
        case Scalar::I8:name="byte";break;case Scalar::U8:name="ubyte";break;
        case Scalar::I16:name="short";break;case Scalar::U16:name="ushort";break;
        case Scalar::I32:name="int";break;case Scalar::U32:name="uint";break;
        case Scalar::I64:name="long";break;case Scalar::U64:name="ulong";break;
        case Scalar::F16:name="half";break;case Scalar::F32:name="float";break;case Scalar::F64:name="double";break;
        case Scalar::Pointer:name="MemoryAddress";break;case Scalar::Boolean:name="bool";break;default:break;
        }
        return TypeInfo::FromName(name ? name : "");
    }
    static bool ResolveSchemaSymbol(void* context,const Text& name,I::Paramiter& out)
    {
        auto& self=*static_cast<Impl*>(context); const CallParameter* parameters=nullptr; size_t count=0; bool native=false;
        if (self.Bindings && self.Bindings->Describe(name.CStr(),parameters,count,native))
        { out.Operand=native ? I::OperandKind::Event : I::OperandKind::Node; out.TypeResolved=true; return true; }
        const size_t cell=self.FindCell(name); if (cell==None) return false;
        const auto& storage=self.Cells[cell].Storage;
        out.Operand=I::OperandKind::Variable;
        const auto* declared=self.Type(name);
        out.DefincionType=declared && declared->NativeSymbol ? *declared : ValueType(storage.Type);
        out.TypeResolved=out.DefincionType.NativeSymbol || (storage.Type!=Scalar::Opaque && storage.Type!=Scalar::Unset && (storage.Type!=Scalar::Pointer || out.DefincionType.Type==TypeInfo::Kind::MemoryAddress));
        out.IsReadOnly=storage.ReadOnly; return true;
    }
    static bool ResolveSchemaSignature(void* context,const Text& name,size_t& count,size_t index,AssemblyValidator::CallParameter& out)
    {
        auto& self=*static_cast<Impl*>(context); const CallParameter* parameters=nullptr; bool native=false;
        if (!self.Bindings || !self.Bindings->Describe(name.CStr(),parameters,count,native)) return false;
        if (index==None) return true;
        if (index>=count) return false;
        const auto& p=parameters[index];
        out.Type=p.AssemblyType ? *p.AssemblyType : ValueType(NativeScalar(p));
        out.Flow=p.SourceParameter ? (p.SourceParameter->Flow==VariableDeclaration::Direction::Out ? I::Paramiter::Output : I::Paramiter::Input) : (p.Pass==Passing::Result || p.Pass==Passing::ReferenceResult ? I::Paramiter::Output : I::Paramiter::Input);
        out.Reference=p.Pass==Passing::Reference || p.Pass==Passing::RValueReference;
        out.ReadOnly=!p.Writable;
        return out.Type.IsBuiltin() || out.Type.IsUserDefined() || out.Type.Name.Equals(Text("bool"));
    }
    bool Link(const AssemblyProgram& program,const InterpreterHost& host,const CallBindings* bindings)
    {
        SourceProgram=&program; Host=host; Bindings=bindings;
        Executable=program;
        AssemblyValidator::Context typeContext;typeContext.Symbols=Host.Symbols;typeContext.Scope=program.Declaration;
        if(!AssemblyValidator::ResolveTypes(Executable,typeContext).Success)return Fail(ExecutionError::InvalidType);
        if (!Executable.Origins.Count()) Executable.Origins.Resize(Executable.Code.Count());
        Text expansionError;
        if (!AssemblyOptimizer::ExpandLinks(Executable,expansionError))
            return Fail(strstr(expansionError.CStr(),"Recursive link") ? ExecutionError::RecursiveExec : ExecutionError::InvalidInstruction);
        Program=&Executable; const auto& executable=Executable; Count=executable.Code.Count();
        if (!Count || (executable.Origins.Count() && executable.Origins.Count()!=Count)) return Fail(ExecutionError::InvalidInstruction);
        Code=new Op[Count];
        CellCapacity=executable.Parameters.Count()+executable.Slots.Count()+1;
        for (const auto& op:executable.Code)
        {
            if (CellCapacity>SIZE_MAX-op.Paramiters.Count()) return Fail(ExecutionError::OutOfMemory);
            CellCapacity+=op.Paramiters.Count();
        }
        Cells=new Cell[CellCapacity]; Parameters=new size_t[CellCapacity];
        for (PC=0;PC<Count;++PC)
        {
            auto op=executable.Code[PC]; unsigned long long min=0,max=0;
            if (!op.GetExpectedParamiterCount(min,max) || op.Paramiters.Count()<min || op.Paramiters.Count()>max) return Fail(ExecutionError::InvalidInstruction);
            if (op.Kind==I::Label)
            {
                for (size_t j=0;j<PC;++j) if (executable.Code[j].Kind==I::Label && executable.Code[j].Paramiters[0].ParamiterText.Equals(op.Paramiters[0].ParamiterText)) return Fail(ExecutionError::DuplicateLabel);
                if (Register(op.Paramiters[0].ParamiterText)!=None) return Fail(ExecutionError::InvalidOperand);
            }
        }
        for (const auto& p:executable.Parameters) if (!p.Type.Name.Equals(Text("exec")))
            if (AddCell(p.Name,true,p.IsOutput,p.IsReference,p.IsReadOnly)==None) return false;
        if (!executable.Parameters.Count()) for (const auto& s:executable.Slots) if ((s.IsInput || s.IsOutput) && !s.Type.Name.Equals(Text("exec")))
            if (AddCell(s.Name,true,s.IsOutput,s.IsReference,s.IsReadOnly)==None) return false;
        for (PC=0;PC<Count;++PC)
        {
            const auto& source=executable.Code[PC]; auto& op=Code[PC]; op.Kind=source.Kind; op.Count=source.Paramiters.Count(); op.Args=new Operand[op.Count];
            if (op.Kind==I::Label) continue;
            for (size_t p=0;p<op.Count;++p)
            {
                const Text& text=source.Paramiters[p].ParamiterText;
                if (op.Kind==I::Call && p==0)
                {
                    RegisterWord literal;
                    if (Register(text)!=None || Literal(text.CStr(),literal) || Label(text)!=None) return Fail(ExecutionError::InvalidOperand,p);
                    continue;
                }
                const bool target=(op.Kind==I::Jump && p+1==op.Count) || op.Kind==I::Link;
                if (target)
                {
                    const size_t index=Label(text);
                    if (index!=None) { op.Args[p].Kind=OperandKind::Label; op.Args[p].Index=index; }
                    else if ((op.Kind==I::Jump || op.Kind==I::Link) && executable.IsExecOutput(text))
                    { if (!Host.Exec) return Fail(ExecutionError::MissingExecHandler,p); op.Args[p].Kind=OperandKind::Exec; }
                    else return Fail(ExecutionError::MissingLabel,p);
                    continue;
                }
                if (!ParseOperand(op.Args[p],source.Paramiters[p])) { Error.Operand=p; return false; }
            }
            const auto writable=[&](size_t p) -> bool
            {
                const auto kind=op.Args[p].Kind;
                return (kind==OperandKind::Reg || kind==OperandKind::Cell || kind==OperandKind::Discard) && !Storage(op.Args[p]).ReadOnly;
            };
            if (op.Kind==I::Call)
            {
                if (!Bindings) return Fail(ExecutionError::NativeCall);
                op.Signature=new CallParameter[op.Count-1]; op.Addresses=new void*[op.Count-1]; LinkingCall=PC; LinkingArgument=0;
                auto call=source;
                for (size_t p=1;p<op.Count;++p) if (op.Args[p].Kind==OperandKind::Discard) call.Paramiters[p].ParamiterText=Text("__vm_discard");
                if (!Bindings->Bind(call,ResolveCall,this,Host.NativeReceiver,op.Call,Error.Call)) return Fail(ExecutionError::NativeCall,Error.Call.Operand+1);
                if (LinkingArgument!=op.Count-1) return Fail(ExecutionError::InvalidOperand);
                continue;
            }
            if (op.Kind==I::Jump || op.Kind==I::Link || op.Kind==I::Return || op.Kind==I::Yield || op.Kind==I::Trap || op.Kind==I::DebugBreak || op.Kind==I::Copy || op.Kind==I::Fill || op.Kind==I::Free || op.Kind==I::Cast || op.Kind==I::ReinterpretCast) continue;
            size_t output=0;
            if (op.Kind==I::Store || op.Kind==I::Select || op.Kind==I::Cast || op.Kind==I::ReinterpretCast) output=1;
            if (!writable(output)) return Fail(ExecutionError::ReadOnlyStorage,output);
            if (op.Kind==I::Load && op.Args[1].Kind!=OperandKind::Cell && op.Args[1].Kind!=OperandKind::Address) return Fail(ExecutionError::InvalidOperand,1);
        }
        AssemblyProgram validated=executable; AssemblyValidator::Context context;
        context.Symbols=Host.Symbols; context.Scope=Program->Declaration; context.User=this; context.Symbol=ResolveSchemaSymbol; context.Signature=ResolveSchemaSignature;
        const auto checked=AssemblyValidator::ResolveAndValidate(validated,context);
        if (!checked.Success)
        { PC=checked.Failure.Instruction; return Fail(ExecutionError::InvalidOperand,checked.Failure.Operand); }
        PC=0; Error={}; return true;
    }
    bool Finish()
    {
        if (Invoked) for (size_t i=0;i<ParameterCount;++i)
        {
            auto& cell=Cells[Parameters[i]];
            if (cell.Output && !cell.Reference && cell.Argument)
            {if(cell.CompositeCopy.Data()){Text error;if(!cell.CompositeCopy.CopyTo(cell.Argument,error))return Fail(ExecutionError::OutOfMemory);}else memcpy(cell.Argument,cell.Storage.Address,cell.Storage.Size);}
        }
        Invoked=false; Status=ExecutionState::Completed; return true;
    }
    bool Transfer(Operand& target,size_t targetOperand,bool inlineBody)
    {
        if (target.Kind==OperandKind::Exec)
        {
            if (!Host.Exec || !Host.Exec(Host.Context,Program->Code[PC].Paramiters[targetOperand].ParamiterText.CStr())) return Fail(ExecutionError::ExecHandler,targetOperand);
            if (inlineBody) ++PC;
            else Finish(); // A jump never resumes the instruction after itself.
            return true;
        }
        if (inlineBody) return Fail(ExecutionError::InvalidInstruction,targetOperand);
        PC=target.Index; return true;
    }
    bool Arithmetic(Op& op)
    {
        if (op.Kind==I::Nearest) return Fail(ExecutionError::UnsupportedInstruction);
        RegisterWord a,b;
        if (!Read(op.Args[1],a)) return false;
        const bool unary=op.Count==2;
        if (!unary && !Read(op.Args[2],b)) return false;
        const bool shift=op.Kind==I::LeftShift || op.Kind==I::RightShift;
        if(!unary && a.Type==Scalar::Pointer && (op.Kind==I::Add||op.Kind==I::Subtract) && !Floating(b.Type) && b.Type!=Scalar::Pointer)
        {
            if(Signed(b.Type)&&Integer(b)<0)return Fail(ExecutionError::InvalidArguments,2);
            if(op.Kind==I::Add && b.Bits>UINTPTR_MAX-a.Bits)return Fail(ExecutionError::ArithmeticOverflow);
            if(op.Kind==I::Subtract && b.Bits>a.Bits)return Fail(ExecutionError::ArithmeticOverflow);
            return Write(op.Args[0],{op.Kind==I::Add?a.Bits+b.Bits:a.Bits-b.Bits,Scalar::Pointer});
        }
        if (!unary && a.Type!=b.Type && !(shift && !Floating(b.Type) && Interpreter::ScalarSize(b.Type))) return Fail(ExecutionError::TypeMismatch,2);
        if (a.Type==Scalar::Pointer && !unary && (op.Kind==I::Equal || op.Kind==I::NotEqual))
            return Write(op.Args[0],{uint64_t(op.Kind==I::Equal ? a.Bits==b.Bits : a.Bits!=b.Bits),Scalar::I32});
        if (a.Type==Scalar::Opaque || a.Type==Scalar::Pointer || a.Type==Scalar::Unset) return Fail(ExecutionError::InvalidType,1);
        RegisterWord result=a;
        if (Floating(a.Type))
        {
            const double x=Number(a),y=unary ? 0 : Number(b); double z=0; bool compare=false,value=false;
            switch (op.Kind)
            {
            case I::Add:z=x+y;break; case I::Subtract:z=x-y;break; case I::Multiply:z=x*y;break; case I::Divide:z=x/y;break;
            case I::Remainder:z=fmod(x,y);break;
            case I::Min:z=(isnan(x) || isnan(y)) ? x+y : x==y ? (signbit(x) ? x : y) : x<y ? x : y;break;
            case I::Max:z=(isnan(x) || isnan(y)) ? x+y : x==y ? (signbit(x) ? y : x) : x>y ? x : y;break;
            case I::Nearest:return Fail(ExecutionError::UnsupportedInstruction);
            case I::Ceil:z=ceil(x);break; case I::Floor:z=floor(x);break; case I::Truncate:z=trunc(x);break;
            case I::Absolute:z=fabs(x);break; case I::Negation:z=-x;break; case I::Sqrt:z=sqrt(x);break; case I::Copysign:z=copysign(x,y);break;
            case I::Equal:compare=true;value=x==y;break; case I::NotEqual:compare=true;value=x!=y;break;
            case I::GreaterThan:compare=true;value=x>y;break; case I::LessThan:compare=true;value=x<y;break;
            case I::GreaterThanEqual:compare=true;value=x>=y;break; case I::LessThanEqual:compare=true;value=x<=y;break;
            default:return Fail(ExecutionError::InvalidType);
            }
            result=compare ? RegisterWord{uint64_t(value),Scalar::I32} : Real(z,a.Type);
        }
        else
        {
            const uint64_t x=a.Bits&Mask(a.Type),y=b.Bits&Mask(a.Type); const int64_t sx=Integer(a),sy=Integer(b);
            uint64_t z=0; const bool sign=Signed(a.Type); bool comparison=false;
            switch (op.Kind)
            {
            case I::Add:z=x+y;break;case I::Subtract:z=x-y;break;case I::Multiply:z=x*y;break;
            case I::Divide:case I::Remainder:
                if (!y) return Fail(ExecutionError::DivideByZero,2);
                if (sign && x==(uint64_t(1)<<(Interpreter::ScalarSize(a.Type)*8-1)) && sy==-1) { if (op.Kind==I::Remainder) z=0; else return Fail(ExecutionError::ArithmeticOverflow); }
                else z=sign ? uint64_t(op.Kind==I::Divide ? sx/sy : sx%sy) : op.Kind==I::Divide ? x/y : x%y;
                break;
            case I::And:z=x&y;break;case I::Or:z=x|y;break;case I::XOr:z=x^y;break;
            case I::LeftShift:case I::RightShift:
            {
                const uint64_t amount=y%(Interpreter::ScalarSize(a.Type)*8);
                if (op.Kind==I::LeftShift) z=x<<amount;
                else { z=x>>amount; if (sign && sx<0 && amount) z|=Mask(a.Type)^(Mask(a.Type)>>amount); }
                break;
            }
            case I::Min:z=(sign ? sx<sy : x<y) ? x : y;break;case I::Max:z=(sign ? sx>sy : x>y) ? x : y;break;
            case I::Negation:z=uint64_t(0)-x;break;case I::Absolute:z=sign && sx<0 ? uint64_t(0)-x : x;break;
            case I::Equal:z=x==y;comparison=true;break;case I::NotEqual:z=x!=y;comparison=true;break;
            case I::GreaterThan:z=sign ? sx>sy : x>y;comparison=true;break;case I::LessThan:z=sign ? sx<sy : x<y;comparison=true;break;
            case I::GreaterThanEqual:z=sign ? sx>=sy : x>=y;comparison=true;break;case I::LessThanEqual:z=sign ? sx<=sy : x<=y;comparison=true;break;
            default:return Fail(ExecutionError::InvalidType);
            }
            result={z & (comparison ? UINT32_MAX : Mask(a.Type)),comparison ? Scalar::I32 : a.Type};
        }
        return Write(op.Args[0],result);
    }
    bool BoundValue(const MemoryRange::Bound& bound,uint64_t& value)
    {
        if(!bound.IsRegister){value=bound.Value;return true;}
        const auto& word=Regs[bound.Register];
        if(word.Type==Scalar::Unset || word.Type==Scalar::Pointer || word.Type==Scalar::Opaque || Floating(word.Type))return Fail(ExecutionError::InvalidType);
        if(Signed(word.Type) && Integer(word)<0)return Fail(ExecutionError::InvalidOperand);
        value=word.Bits&Mask(word.Type);return true;
    }
    bool Extent(Operand& range,size_t& offset,size_t& bytes)
    {
        uint64_t start=0,end=0;if(!BoundValue(range.Range.Start,start)||!BoundValue(range.Range.End,end))return false;
        if(end<start || !range.Size || end>SIZE_MAX/range.Size)return Fail(ExecutionError::ArithmeticOverflow);
        offset=static_cast<size_t>(start)*range.Size;bytes=static_cast<size_t>(end-start)*range.Size;return true;
    }
    bool Span(Operand& base,Operand& range,void*& pointer,size_t& bytes)
    {
        RegisterWord address;if(!Read(base,address))return false;
        if(address.Type!=Scalar::Pointer)return Fail(ExecutionError::TypeMismatch);
        size_t offset=0;if(!Extent(range,offset,bytes))return false;
        if(address.Bits>UINTPTR_MAX-offset || address.Bits+offset>UINTPTR_MAX-bytes)return Fail(ExecutionError::ArithmeticOverflow);
        if(bytes && !address.Bits)return Fail(ExecutionError::InvalidOperand);
        void* origin=reinterpret_cast<void*>(static_cast<uintptr_t>(address.Bits));
        if(!Host.Memory->Check(origin,offset,bytes))return Fail(ExecutionError::InvalidOperand);
        pointer=reinterpret_cast<void*>(static_cast<uintptr_t>(address.Bits)+offset);return true;
    }
    bool Cast(Op& op)
    {
        auto& source=op.Args[0];auto& target=op.Args[1];
        if(source.Range.ExplicitStart || target.Range.ExplicitStart || !source.Range.End.IsRegister || !target.Range.End.IsRegister)return Fail(ExecutionError::InvalidOperand);
        const auto& from=Regs[source.Range.End.Register];const auto& to=Regs[target.Range.End.Register];
        if(from.Type!=Scalar::Pointer || to.Type!=Scalar::Pointer)return Fail(ExecutionError::TypeMismatch);
        void* input=reinterpret_cast<void*>(static_cast<uintptr_t>(from.Bits));void* output=reinterpret_cast<void*>(static_cast<uintptr_t>(to.Bits));
        if(!input || !output || !Host.Memory->Check(input,0,source.Size) || !Host.Memory->Check(output,0,target.Size))return Fail(ExecutionError::InvalidOperand);
        if(op.Kind==I::ReinterpretCast)
        { if(source.Size!=target.Size)return Fail(ExecutionError::TypeMismatch);memcpy(output,input,source.Size);return true; }
        if(source.Hint==Scalar::Opaque || target.Hint==Scalar::Opaque)
        { if(!source.Range.TypeName.Equals(target.Range.TypeName) || source.Size!=target.Size)return Fail(ExecutionError::UnsupportedInstruction);memcpy(output,input,source.Size);return true; }
        RegisterWord value={0,source.Hint};memcpy(&value.Bits,input,source.Size);
        const Scalar type=target.Hint;const size_t size=target.Size;
        if((type==Scalar::Pointer || value.Type==Scalar::Pointer) && type!=value.Type)return Fail(ExecutionError::TypeMismatch);
        RegisterWord result;result.Type=type;
        if(type==Scalar::Boolean)result.Bits=Truth(value) ? 1 : 0;
        else if(Floating(type))result=Real(Number(value),type);
        else if(Floating(value.Type))
        {
            const double n=trunc(Number(value)),limit=ldexp(1.0,int(size*8-(Signed(type) ? 1 : 0)));
            if(!isfinite(n)||n<(Signed(type) ? -limit : 0)||n>=limit)return Fail(ExecutionError::ArithmeticOverflow);
            result.Bits=Signed(type) ? uint64_t(static_cast<int64_t>(n)) : static_cast<uint64_t>(n);
        }
        else result.Bits=Signed(value.Type) ? uint64_t(Integer(value)) : value.Bits;
        result.Bits&=Mask(type);memcpy(output,&result.Bits,size);return true;
    }
    bool Call(Op& op)
    {
        for (size_t p=1;p<op.Count;++p)
        {
            auto& operand=op.Args[p]; const auto& signature=op.Signature[p-1]; RuntimeStorage storage=Storage(operand);if(!ArrayArgument(operand,signature,storage))return Fail(ExecutionError::InvalidArguments,p);
            if (!storage.Address || storage.Size<signature.Size || reinterpret_cast<uintptr_t>(storage.Address)%signature.Alignment) return Fail(ExecutionError::InvalidArguments,p);
            const Scalar type=NativeScalar(signature);
            if (operand.Kind==OperandKind::Reg && signature.Pass!=Passing::Result && signature.Pass!=Passing::ReferenceResult)
            {
                const auto& reg=Regs[operand.Index];
                if (reg.Type==Scalar::Unset) return Fail(ExecutionError::UninitializedRegister,p);
                if (type!=Scalar::Unset && reg.Type!=type && !(type==Scalar::Boolean && !Floating(reg.Type) && reg.Bits<=1)) return Fail(ExecutionError::TypeMismatch,p);
            }
            op.Addresses[p-1]=storage.Address;
            operand.GraphViewOwner=false;operand.GraphViewWritable=signature.Writable;
            if(operand.Kind==OperandKind::Indirect && operand.GraphView)
            {
                operand.GraphViewOwner=true;
                for(size_t previous=1;previous<p;++previous)
                {
                    auto& other=op.Args[previous];if(other.Kind!=OperandKind::Indirect||!other.GraphViewOwner||other.IndirectAddress!=operand.IndirectAddress)continue;
                    operand.GraphViewOwner=false;other.GraphViewWritable=other.GraphViewWritable||signature.Writable;op.Addresses[p-1]=op.Addresses[previous-1];break;
                }
            }
        }
        for(size_t p=1;p<op.Count;++p)if(op.Args[p].GraphViewOwner)
        {
            if(Host.GraphElementRetain&&Host.GraphElementRetain(Host.Context,op.Args[p].GraphIdentity))continue;
            for(size_t previous=1;previous<p;++previous)if(op.Args[previous].GraphViewOwner&&Host.GraphElementCommit)Host.GraphElementCommit(Host.Context,nullptr,op.Args[previous].GraphIdentity);
            return Fail(ExecutionError::InvalidArguments,p);
        }
        const auto executor=Host.AssemblyExecutor ? Host.AssemblyExecutor : Interpreter::ExecuteAssembly;
        Cell* constructed=nullptr;const auto* native=op.Call.NativeFunction();
        if(native&&native->Kind==VE_Reflect::FunctionKind::Constructor&&op.Count>1&&op.Args[op.Count-1].Kind==OperandKind::Cell)
        {auto& cell=Cells[op.Args[op.Count-1].Index];if(cell.NativeDestroy){constructed=&cell;if(cell.NativeLive){cell.NativeLive=false;cell.NativeDestroy(cell.Storage.Address,nullptr,nullptr);}}}
        const CallError error=op.Call.ExecuteWithArguments(op.Addresses,Host.NativeReceiver,executor,Host.AssemblyExecutor ? Host.Context : this);
        for(size_t p=1;p<op.Count;++p)
        {
            auto& operand=op.Args[p];if(!operand.GraphViewOwner)continue;
            void* destination=error==CallError::None&&Status!=ExecutionState::Failed&&operand.GraphViewWritable?operand.IndirectAddress:nullptr;
            if(!Host.GraphElementCommit||!Host.GraphElementCommit(Host.Context,destination,operand.GraphIdentity))return Fail(ExecutionError::InvalidArguments,p);
        }
        if(constructed&&error==CallError::None)constructed->NativeLive=true;
        if(error==CallError::Trapped){if(Status!=ExecutionState::Failed)Fail(ExecutionError::Trap);return false;}
        if(Status==ExecutionState::Failed)return false;
        if (op.Waiting) { Status=ExecutionState::Suspended; return true; }
        if (error!=CallError::None) { Error.Call.Error=error; return Fail(ExecutionError::NativeCall); }
        for (size_t p=1;p<op.Count;++p)
        {
            auto& arg=op.Args[p]; const auto& signature=op.Signature[p-1];
            if (arg.Kind==OperandKind::Reg && signature.Writable)
            {
                const auto type=NativeScalar(signature);
                if (type==Scalar::Boolean) Regs[arg.Index]={uint64_t((Regs[arg.Index].Bits&255)!=0),Scalar::I32};
                else if (type!=Scalar::Unset) Regs[arg.Index].Type=type;
            }
        }
        ++PC; return true;
    }
    ExecutionState Run()
    {
        if (Active) { Fail(ExecutionError::RecursiveExec); return Status; }
        Active=true; Status=ExecutionState::Running;
        try
        {
        while (PC<Count && Status==ExecutionState::Running)
        {
            auto& op=Code[PC]; RegisterWord value;
            switch (op.Kind)
            {
            case I::Label:++PC;break;
            case I::Trap:Fail(ExecutionError::Trap);break;
            case I::DebugBreak:
            {
                ExecutionDiagnostic location; location.Instruction=PC;
                if (PC<Program->Origins.Count()) location.Source=Program->Origins[PC];
                ++PC;
                if (Host.DebugBreak && Host.DebugBreak(Host.Context,location))
                { Error=location; Status=ExecutionState::Suspended; }
                break;
            }
            case I::Move:
                if (Read(op.Args[1],value) && Write(op.Args[0],value)) ++PC;break;
            case I::Load:
                if((op.Args[1].Kind==OperandKind::Cell||op.Args[1].Kind==OperandKind::Indirect) && Storage(op.Args[1]).Type==Scalar::Opaque)
                {
                    const auto storage=Storage(op.Args[1]);
                    if(!storage.Address){Fail(ExecutionError::MissingStorage);break;}
                    value={uint64_t(reinterpret_cast<uintptr_t>(storage.Address)),Scalar::Pointer};
                    if(Write(op.Args[0],value))++PC;
                }
                else if(Read(op.Args[1],value) && Write(op.Args[0],value))++PC;
                break;
            case I::Store:
                if (Read(op.Args[0],value) && Write(op.Args[1],value)) ++PC;
                break;
            case I::Return:
                Finish();
                break;
            case I::Jump:
                if (op.Count==2) { if (!Read(op.Args[0],value)) break; if (!Truth(value)) { ++PC; break; } }
                Transfer(op.Args[op.Count-1],op.Count-1,false); break;
            case I::Link:Transfer(op.Args[0],0,true);break;
            case I::Yield:
                ++PC;
                if (Program->IsAsync && Host.Yield)
                { if (Host.Yield(Host.Context,true)) Status=ExecutionState::Suspended; }
                else SyncNoOp();
                break;
            case I::Call:Call(op);break;
            case I::Select:
            {
                if (!Read(op.Args[0],value)) break;
                if (Floating(value.Type) || (Signed(value.Type) && Integer(value)<0)) { Fail(ExecutionError::SelectOutOfRange); break; }
                const uint64_t index=value.Bits & Mask(value.Type);
                if (op.Count==3 && (op.Args[2].Bytes || Storage(op.Args[2]).Type==Scalar::Opaque))
                {
                    auto storage=Storage(op.Args[2]); const Scalar type=op.Args[2].Hint;
                    const size_t size=Interpreter::ScalarSize(type);
                    if (!size || index>=storage.Size/size) { Fail(ExecutionError::SelectOutOfRange); break; }
                    value={0,type}; memcpy(&value.Bits,static_cast<unsigned char*>(storage.Address)+index*size,size);
                }
                else
                {
                    if (index>=op.Count-2) { Fail(ExecutionError::SelectOutOfRange); break; }
                    RegisterWord candidate; Scalar type=Scalar::Unset;
                    for (size_t i=2;i<op.Count;++i)
                    {
                        if (!Read(op.Args[i],candidate)) break;
                        if (type!=Scalar::Unset && type!=candidate.Type) { Fail(ExecutionError::TypeMismatch,i); break; }
                        type=candidate.Type; if (i==size_t(index)+2) value=candidate;
                    }
                    if (Status==ExecutionState::Failed) break;
                }
                if (Write(op.Args[1],value)) ++PC;
                break;
            }
            case I::Cast:case I::ReinterpretCast:if (Cast(op)) ++PC;break;
            case I::New:
            {
                size_t offset=0,bytes=0;
                if(op.Args[1].Range.ExplicitStart || !Extent(op.Args[1],offset,bytes))break;
                void* memory=nullptr;
                const size_t alignment=op.Args[1].Alignment;
                if(!Host.Memory->Allocate(bytes,alignment ? alignment : 1,memory)){Fail(ExecutionError::OutOfMemory);break;}
                if(!Write(op.Args[0],{uint64_t(reinterpret_cast<uintptr_t>(memory)),Scalar::Pointer}))Host.Memory->Free(memory);else ++PC;
                break;
            }
            case I::Free:
                if(Read(op.Args[0],value))
                {
                    if(value.Type!=Scalar::Pointer){Fail(ExecutionError::TypeMismatch);break;}
                    if(!Host.Memory->Free(reinterpret_cast<void*>(static_cast<uintptr_t>(value.Bits)))){Fail(ExecutionError::InvalidOperand);break;}
                    ++PC;
                }
                break;
            case I::Fill:
            {
                void* target=nullptr;size_t bytes=0;
                if(!Span(op.Args[0],op.Args[1],target,bytes)||!Read(op.Args[2],value))break;
                if(Floating(value.Type)||value.Type==Scalar::Pointer||value.Type==Scalar::Opaque){Fail(ExecutionError::InvalidType);break;}
                if(bytes)memset(target,static_cast<int>(value.Bits&255),bytes);++PC;break;
            }
            case I::Copy:
            {
                void *source=nullptr,*target=nullptr;size_t bytes=0,capacity=0;
                if(!Span(op.Args[0],op.Args[1],source,bytes)||!Span(op.Args[2],op.Args[3],target,capacity))break;
                if(bytes>capacity){Fail(ExecutionError::InvalidOperand);break;}
                if(bytes)memcpy(target,source,bytes);++PC;break;
            }
            default:if (Arithmetic(op)) ++PC;break;
            }
        }
        if (Status==ExecutionState::Running) Fail(ExecutionError::MissingReturn);
        }
        catch (...) { Fail(ExecutionError::HostException); }
        Active=false;if(Status==ExecutionState::Completed || Status==ExecutionState::Failed){ClearLocals();for(size_t n=ParameterCount;n>0;--n){auto& cell=Cells[Parameters[n-1]];if(!cell.Reference&&cell.CompositeCopy.Data()){Text error;if(!cell.CompositeCopy.Reset(error))Fail(ExecutionError::OutOfMemory);}}}return Status;
    }
};

Interpreter::~Interpreter() { delete _impl; }
bool Interpreter::Bind(const AssemblyProgram& program,const InterpreterHost& inputHost,const CallBindings* bindings,ExecutionDiagnostic& diagnostic)
{
    InterpreterHost host=inputHost;if(!host.Memory)host.Memory=&_memory;
    diagnostic={};
    if (_impl && (_impl->Active || _impl->Status==ExecutionState::Suspended)) { diagnostic.Error=ExecutionError::Busy; return false; }
    Impl* linked=nullptr;
    try { linked=new Impl; linked->Owner=this; if (!linked->Link(program,host,bindings)) { diagnostic=linked->Error; delete linked; return false; } }
    catch (...) { delete linked; diagnostic.Error=ExecutionError::OutOfMemory; return false; }
    delete _impl; _impl=linked; return true;
}
ExecutionState Interpreter::Begin(const char* entry)
{
    if (!_impl) return ExecutionState::Empty;
    auto& vm=*_impl;
    if (vm.Active || vm.Status==ExecutionState::Suspended) { vm.Fail(ExecutionError::Busy); return vm.Status; }
    size_t start=0;
    if (entry && *entry) { start=vm.Label(Text(entry)); if (start==None) { vm.Fail(ExecutionError::InvalidEntry); return vm.Status; } }
    if (!vm.Invoked)
    {
        for (size_t i=0;i<vm.ParameterCount;++i)
        {
            auto& cell=vm.Cells[vm.Parameters[i]]; cell.Argument=cell.RootAddress;
            cell.Storage.Address=cell.Reference ? cell.RootAddress : cell.Copy;
            if (!cell.Reference && !cell.Output && cell.Copy!=cell.RootAddress)
            {if(cell.CompositeCopy.Data()){AssemblyProgram::Text error;if(!(vm.Host.CopyValue?vm.Host.CopyValue(vm.Host.Context,cell.ValueType,cell.Copy,cell.RootAddress):cell.CompositeCopy.Assign(cell.RootAddress,error))){vm.Fail(ExecutionError::OutOfMemory);return vm.Status;}}else memcpy(cell.Copy,cell.RootAddress,cell.CopySize);}
        }
        vm.Invoked=true;
    }
    vm.PC=start; vm.Error={};if(!vm.InitializeLocals())return vm.Status;return vm.Run();
}
ExecutionState Interpreter::Resume()
{
    if (!_impl) return ExecutionState::Empty;
    if (_impl->Status!=ExecutionState::Suspended) { _impl->Fail(ExecutionError::InvalidEntry); return _impl->Status; }
    return _impl->Run();
}
ExecutionState Interpreter::Invoke(void* const* args,size_t count,const char* entry)
{
    if (!_impl) return ExecutionState::Empty;
    auto& vm=*_impl;
    if (vm.Active || vm.Status==ExecutionState::Suspended) { vm.Fail(ExecutionError::RecursiveExec); return vm.Status; }
    if (count!=vm.ParameterCount || (count && !args)) { vm.Fail(ExecutionError::InvalidArguments); return vm.Status; }
    for (size_t i=0;i<count;++i) if (!args[i]) { vm.Fail(ExecutionError::InvalidArguments,i); return vm.Status; }
    for (size_t i=0;i<count;++i)
    {
        auto& cell=vm.Cells[vm.Parameters[i]]; cell.Argument=args[i];
        cell.Storage.Address=cell.Reference ? args[i] : cell.Copy;
        if (!cell.Reference && !cell.Output)
        {if(cell.CompositeCopy.Data()){AssemblyProgram::Text error;if(!(vm.Host.CopyValue?vm.Host.CopyValue(vm.Host.Context,cell.ValueType,cell.Copy,args[i]):cell.CompositeCopy.Assign(args[i],error))){vm.Fail(ExecutionError::OutOfMemory);return vm.Status;}}else memcpy(cell.Copy,args[i],cell.CopySize);}
    }
    vm.Invoked=true; return Begin(entry);
}
ExecutionState Interpreter::State() const { return _impl ? _impl->Status : ExecutionState::Empty; }
const ExecutionDiagnostic& Interpreter::Diagnostic() const { static const ExecutionDiagnostic empty={ExecutionError::NotBound}; return _impl ? _impl->Error : empty; }
RegisterWord* Interpreter::Registers() { return _impl ? _impl->Regs : nullptr; }
RuntimeStorage Interpreter::Storage(const char* name) const
{
    if (!_impl || !name) return {};
    const size_t index=_impl->FindCell(Text(name));
    return index==None ? RuntimeStorage{} : _impl->Cells[index].Storage;
}
const char* Interpreter::ErrorName(ExecutionError error)
{
#define NAME(value) case ExecutionError::value:return #value;
    switch (error)
    {
    NAME(None) NAME(NotBound) NAME(InvalidInstruction) NAME(InvalidOperand) NAME(MissingStorage) NAME(ReadOnlyStorage)
    NAME(InvalidType) NAME(TypeMismatch) NAME(UninitializedRegister) NAME(MissingLabel) NAME(DuplicateLabel)
    NAME(LabelAsValue) NAME(InvalidEntry) NAME(MissingReturn) NAME(RecursiveExec) NAME(DivideByZero)
    NAME(ArithmeticOverflow) NAME(InvalidShift) NAME(SelectOutOfRange) NAME(NativeCall) NAME(MissingExecHandler)
    NAME(ExecHandler) NAME(InvalidArguments) NAME(OutOfMemory) NAME(Busy) NAME(HostException) NAME(UnsupportedInstruction) NAME(Trap)
    }
#undef NAME
    return "UnknownExecutionError";
}
CallError Interpreter::ExecuteAssembly(void* context,const AssemblyCallTarget& target,void* const* args,size_t count)
{
    auto* parent=static_cast<Impl*>(context); auto* child=static_cast<Interpreter*>(target.Instance);
    if (!parent || !child || !child->_impl || child->_impl->SourceProgram!=target.Program || (target.Entry!=AssemblyCallTarget::DefaultEntry && target.Entry>=target.Program->Code.Count())) return CallError::MissingAssemblyExecutor;
    auto& op=parent->Code[parent->PC];
    const ExecutionState state=op.Waiting==child ? child->Resume() : child->Invoke(args,count,target.Entry==AssemblyCallTarget::DefaultEntry ? nullptr : target.Program->Code[target.Entry].Paramiters[0].ParamiterText.CStr());
    op.Waiting=state==ExecutionState::Suspended ? child : nullptr;
    if (state==ExecutionState::Failed && child->Diagnostic().Error==ExecutionError::Trap)
    { parent->Error=child->Diagnostic(); parent->Status=ExecutionState::Failed; return CallError::Trapped; }
    return state==ExecutionState::Completed || state==ExecutionState::Suspended ? CallError::None : CallError::InvalidSignature;
}
}

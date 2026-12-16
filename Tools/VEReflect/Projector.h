#pragma once
#include "Emitter.h"
#include "DelegateBindings.h"
namespace ReflectTool
{
struct Projector
{
    const Json& Data;Text DefaultNamespace;bool InstanceMethods=false;Array<Text> Used;
    struct Declaration {size_t Function;Text Name,Pins,Body,Receiverless,ConstructorPins;};Array<Declaration> Accepted;
    Json Report=Json::Obj();Text SourceText;
    Projector(const Json& data,const Text& ns,bool instances):Data(data),DefaultNamespace(ns),InstanceMethods(instances){Report["projected"]=Json::Int(0);Report["unsupported"]=Json::Arr();Report["unprojectedFields"]=Json::Arr();Report["cppGlobalDefaultNamespaceOverride"]=Json::Str(ns);Report["instanceMethods"]=Json::Bool(instances);Report["discoveryNotes"]=data["notes"];}
    const Json* Record(const Text& name)const{size_t n=Find(Data["types"],"name",name);return n==SIZE_MAX?nullptr:&Data["types"].Items[n];}
    bool UsableRecord(const Text& name)const{const auto* record=Record(name);return record&&Eq(record->S("kind"),"Record")&&record->B("accessible")&&record->I("size")>0;}
    Text Logical(const Text& native,const Json& decl)const
    {
        Text ns=decl.S("cpp_namespace");if(!decl.Has("cpp_namespace"))for(const auto& type:Data["types"].Items)if(Eq(type.S("kind"),"Namespace")&&Starts(native,(type.S("name")+"::").CStr())&&type.S("name").Length()>ns.Length())ns=type.S("name");
        Text suffix=ns.IsEmpty()?native:native.Substring(ns.Length()+2);suffix=Replace(suffix,Text("::"),Text("."));if(strchr(suffix.CStr(),'<')){Text clean;for(size_t n=0;n<suffix.Length();++n){char c=suffix[n];if((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='.')clean.Append(&c,1);else clean.Append("_");}while(clean.Length()&&clean[clean.Length()-1]=='_')clean=clean.Substring(0,clean.Length()-1);suffix=clean;}
        Text prefix=ns.IsEmpty()?DefaultNamespace:Replace(ns,Text("::"),Text("."));return prefix.IsEmpty()?suffix:prefix+"."+suffix;
    }
    static Text BaseType(const Json& ref){Text name=Trim(ref.S("canonical"));if(Ends(name,"&"))name=Trim(name.Substring(0,name.Length()-1));if(Starts(name,"const "))name=name.Substring(6);return CppName(name);}
    static Text Scalar(const Json& ref)
    {
        if(!ref["layers"].Items.Count())return Text();Text kind=ref["layers"].Items[ref["layers"].Items.Count()-1].S("kind");int64_t size=ref.I("size");if(Eq(kind,"Boolean"))return Text("bool");if(Eq(kind,"Float"))return Text(size==2?"half":size==4?"float":size==8?"double":"");if(One(kind,"Signed|Unsigned")){Text result(size==1?"byte":size==2?"short":size==4?"int":size==8?"long":"");if(!result.IsEmpty()&&Eq(kind,"Unsigned"))result="u"+result;return result;}return Text();
    }
    Text Type(const Json& ref,bool ignoreVolatile=false)const
    {
        if(!ref["layers"].Items.Count())return Text();for(const auto& layer:ref["layers"].Items)if(One(layer.S("kind"),"Pointer|MemberPointer|Array|Function|Unknown|RValueReference")||(!ignoreVolatile&&(layer.I("qualifiers")&2)))return Text();Text native=BaseType(ref),name=Scalar(ref);if(name.IsEmpty()&&UsableRecord(native))name=Logical(native,*Record(native));if(name.IsEmpty())return name;Text result=(ref["layers"].Items[ref["layers"].Items.Count()-1].I("qualifiers")&1)?"const "+name:name;if(Eq(ref["layers"].Items[0].S("kind"),"LValueReference"))result.Append("&");return result;
    }
    static Text NamespaceOf(const Text& logical){const char* p=strrchr(logical.CStr(),'.');return p?logical.Substring(0,size_t(p-logical.CStr())):Text();}
    static Text ShortName(const Text& logical){const char* p=strrchr(logical.CStr(),'.');return p?Text(p+1):logical;}
    void Prepare()
    {
        for(size_t n=0;n<Data["functions"].Items.Count();++n)
        {
            const auto& f=Data["functions"].Items[n];Text reason=f.S("reason"),kind=f.S("kind"),owner=f.S("owner");bool constructor=Eq(kind,"Constructor");uint32_t flags=uint32_t(f.I("flags"));if(Eq(kind,"Destructor")&&reason.IsEmpty())reason=Text("Destruction requires a lifetime binding");if(!owner.IsEmpty()&&!(flags&V::Static)&&!constructor&&!InstanceMethods&&reason.IsEmpty())reason=Text("Instance receiver projection is not available");if(!owner.IsEmpty()&&!UsableRecord(owner)&&reason.IsEmpty())reason=Text("Template owner projection unavailable");Array<Text> pins,receiverless,ctorPins;Array<Text> needed;
            if(InstanceMethods&&Eq(kind,"CXXMethod")&&!(flags&V::Static)){pins.Add("in "+Text(flags&V::ConstMethod?"const ":"")+Logical(owner,f)+"& nativeThis");AddUnique(needed,owner);}
            for(size_t p=0;p<f["params"].Items.Count();++p)
            {const auto& parameter=f["params"].Items[p];Text type=f.Has("delegate_field")?Text("Event"):Type(parameter["type"]),name=parameter.S("name");if(type.IsEmpty()){if(reason.IsEmpty())reason=Text("Parameter native storage is not projected");break;}if(name.IsEmpty())name="arg"+Num(p);if(Eq(name,"value"))name=Text("in_value");Text pin="in "+type+" "+name;pins.Add(pin);receiverless.Add(pin);ctorPins.Add(pin);Text base=BaseType(parameter["type"]);if(UsableRecord(base))AddUnique(needed,base);}
            if(!Eq(f["result"]["layers"].Items[0].S("kind"),"Void")){Text type=Type(f["result"]);if(type.IsEmpty()){if(reason.IsEmpty())reason=Text("Result native storage is not projected");}else{Text pin="out "+type+" value";pins.Add(pin);receiverless.Add(pin);Text base=BaseType(f["result"]);if(UsableRecord(base))AddUnique(needed,base);}}
            Text name=constructor?Text("Make"):f.S("name");if(!Ident(name)&&reason.IsEmpty())reason=Text("Operator projection unavailable");if(!reason.IsEmpty()){Json skipped=Json::Obj();skipped["signature"]=f["signature"];skipped["source"]=f["source"]["file"];skipped["reason"]=Json::Str(reason);Report["unsupported"].Add(skipped);continue;}
            for(const auto& type:needed)AddUnique(Used,type);Declaration item{n,name,Join(pins,", "),Text(),Join(receiverless,", "),Join(ctorPins,", ")};item.Body=CallbackAttribute(f)+"[External(\"C++\", "+Quote(f.S("signature"))+")]\nevent "+name+"("+item.Pins+");";Accepted.Add(item);
        }
        Report["projected"]=Json::Int(Accepted.Count());
    }
    Text Fields(const Json& record,bool templated=false)
    {
        Text out,last;const char* accesses[]={"public","public","protected","private"};
        for(const auto& f:record["fields"].Items)
        {
            Text access(accesses[f.I("access")]);if(!access.Equals(last)){out.Append(access+":\n");last=access;}Text value=Type(f["type"],true),kind=f["type"]["layers"].Items[0].S("kind");if(Eq(kind,"Pointer"))value=Text("MemoryAddress");
            if(templated){Text candidate=Trim(f["type"].S("spelling"));if(Starts(candidate,"const "))candidate=candidate.Substring(6);while(Ends(candidate,"&"))candidate=Trim(candidate.Substring(0,candidate.Length()-1));for(const auto& formal:record["template_parameters"].Items)if(formal.S("name").Equals(candidate))value=candidate;}
            out.Append("    // C++: "+f["type"].S("spelling")+"; offset "+Num(f.I("offset"))+" bits");if(f.I("flags")&V::Static)out.Append("; static");if(f.I("flags")&V::BitField)out.Append("; bit width "+Num(f.I("width")));out.Append("\n");
            if(!value.IsEmpty()&&!(f.I("flags")&V::Static))out.Append("    "+value+" "+f.S("name")+";\n");else{out.Append("    // "+f["type"].S("spelling")+" "+f.S("name")+"; [native metadata only]\n");Json item=Json::Obj();item["field"]=f["qualified"];item["type"]=f["type"]["canonical"];item["reason"]=Json::Str(Text("Field syntax/storage is not projected; retained in native reflection metadata"));Report["unprojectedFields"].Add(item);}
        }return out;
    }
    Text FormalType(const Json& ref,const Json& record,bool field=false)
    {
        if(!ref["layers"].Items.Count())return Text();Text outer=ref["layers"].Items[0].S("kind");if(Eq(outer,"Pointer"))return field?Text("MemoryAddress"):Text();if(One(outer,"RValueReference|MemberPointer|Array|Function"))return Text();Text base=Trim(ref.S("spelling"));if(Starts(base,"const "))base=base.Substring(6);if(Starts(base,"volatile "))base=base.Substring(9);while(Ends(base,"&"))base=Trim(base.Substring(0,base.Length()-1));Text value=Scalar(ref);for(const auto& p:record["template_parameters"].Items)if(p.S("name").Equals(base))value=base;if(value.IsEmpty())return value;for(const auto& l:ref["layers"].Items)if(!field&&(l.I("qualifiers")&2))return Text();if(ref["layers"].Items[ref["layers"].Items.Count()-1].I("qualifiers")&1)value="const "+value;if(Eq(outer,"LValueReference"))value.Append("&");return value;
    }
    Text TemplateBlueprints(Array<Text>& concreteOwners)
    {
        Text source;size_t methods=0;
        for(const auto& record:Data["types"].Items)
        {
            if(!Eq(record.S("declaration"),"ClassTemplate")||!record["template_parameters"].Items.Count())continue;bool okay=true;Array<Text> formals;for(const auto& p:record["template_parameters"].Items){if(!Eq(p.S("kind"),"TemplateTypeParameter"))okay=false;formals.Add(p.S("name")+Text(p.B("pack")?"...":""));}if(!okay)continue;Array<Text> supported,concrete;
            for(const auto& declaration:Accepted){const auto& f=Data["functions"].Items[declaration.Function];if(Starts(f.S("owner"),(record.S("name")+"<").CStr())){AddUnique(concrete,f.S("owner"));AddUnique(supported,f.S("name"));}}
            if(!concrete.Count())continue;Array<Text> declarations;Text cpp=record.S("name")+"<"+Join(formals,", ")+">";
            for(const auto& f:Data["functions"].Items)
            {
                if(!f.S("owner").Equals(record.S("name"))||!Eq(f.S("kind"),"CXXMethod"))continue;bool found=false;for(const auto& name:supported)if(name.Equals(f.S("name")))found=true;if(!found)continue;Array<Text> pins;if(!(f.I("flags")&V::Static))pins.Add("in "+Text(f.I("flags")&V::ConstMethod?"const ":"")+"Data& this");bool valid=true;
                for(size_t n=0;n<f["params"].Items.Count();++n){const auto& p=f["params"].Items[n];Text value=FormalType(p["type"],record),name=p.S("name");if(value.IsEmpty()){valid=false;break;}if(name.IsEmpty())name="arg"+Num(n);if(Eq(name,"value"))name=Text("in_value");pins.Add("in "+value+" "+name);}
                if(!Eq(f["result"]["layers"].Items[0].S("kind"),"Void")){Text value=FormalType(f["result"],record);if(value.IsEmpty())valid=false;else pins.Add("out "+value+" value");}if(!valid)continue;declarations.Add("        [External(\"C++\", "+Quote(cpp+"::"+f.S("name"))+")]\n        event "+f.S("name")+"("+Join(pins,", ")+");");
            }
            if(!declarations.Count())continue;Text logical=Logical(record.S("name"),record);source.Append("[Namespace("+Quote(NamespaceOf(logical))+")]\nblueprint "+ShortName(logical)+"<"+Join(formals,", ")+">\n{\n    [NativeCppType("+Quote(cpp)+"), NativeCppHeader("+Quote(record["source"].S("file"))+")]\n    struct Data\n    {\n"+Fields(record,true)+"    }\n    library Data\n    {\n"+Join(declarations,"\n\n")+"\n    }\n}\n\n");for(const auto& owner:concrete)AddUnique(concreteOwners,owner);methods+=declarations.Count();
        }
        Report["blueprintMethods"]=Json::Int(methods);return source;
    }
    void Emit()
    {
        Text remainder=DefaultNamespace;
        while(!remainder.IsEmpty()){const char* dot=strchr(remainder.CStr(),'.');Text part=dot?remainder.Substring(0,size_t(dot-remainder.CStr())):remainder;if(!Ident(part))throw Text("CPPGlobalDefaultNamespaceOverride must be empty or a dotted namespace");if(!dot)break;remainder=remainder.Substring(part.Length()+1);if(remainder.IsEmpty())throw Text("Namespace must not end with a dot");}
        Json names=Json::Obj();for(const auto& record:Data["types"].Items)if(UsableRecord(record.S("name"))){Text logical=Logical(record.S("name"),record);if(names.Has(logical.CStr())&&!names[logical.CStr()].Value.Equals(record.S("name")))throw Text("Projected type collision: ")+names[logical.CStr()].Value+" and "+record.S("name")+" both map to "+logical;names[logical.CStr()]=record["name"];}
        Prepare();SourceText=Text("// Generated by native VE_Reflect/libclang. Do not edit.\n");Array<Text> blueprintOwners;if(InstanceMethods)SourceText.Append(TemplateBlueprints(blueprintOwners));
        for(const auto& cpp:Used){bool covered=false;for(const auto& owner:blueprintOwners)if(owner.Equals(cpp))covered=true;if(covered)continue;const auto* record=Record(cpp);if(!record)continue;Text logical=Logical(cpp,*record);SourceText.Append("[Namespace("+Quote(NamespaceOf(logical))+"), NativeCppType("+Quote(cpp)+")");if(InstanceMethods)SourceText.Append(", NativeCppHeader("+Quote((*record)["source"].S("file"))+")");SourceText.Append("]\nstruct "+ShortName(logical)+"\n{\n");if(InstanceMethods)SourceText.Append(Fields(*record));SourceText.Append("}\n\n");}
        Json groups=Json::Obj();Array<Text> free;size_t projected=0;
        for(const auto& declaration:Accepted)
        {
            const auto& f=Data["functions"].Items[declaration.Function];bool covered=false;for(const auto& owner:blueprintOwners)if(owner.Equals(f.S("owner")))covered=true;if(covered)continue;
            if(f.S("owner").IsEmpty()){Text ns=Replace(f.S("cpp_namespace"),Text("::"),Text("."));if(ns.IsEmpty())ns=DefaultNamespace;free.Add("[Namespace("+Quote(ns)+")]\n"+declaration.Body+"\n");}
            else{Text logical=Logical(f.S("owner"),f);if(!groups.Has(logical.CStr()))groups[logical.CStr()]=Json::Arr();groups[logical.CStr()].Add(Json::Str(declaration.Body));}++projected;
        }
        for(size_t n=0;n<groups.Keys.Count();++n){const auto& logical=groups.Keys[n];SourceText.Append("[Namespace("+Quote(NamespaceOf(logical))+")]\nlibrary "+ShortName(logical)+"\n{\n");for(const auto& declaration:groups.Items[n].Items)SourceText.Append("    "+Replace(declaration.Value,Text("\n"),Text("\n    "))+"\n\n");SourceText.Append("}\n\n");}SourceText.Append(Join(free,"\n"));Report["projected"]=Json::Int(projected+Report.I("blueprintMethods"));
    }
    void BaseChain(const Text& native,Array<Text>& chain,size_t depth=0)const
    {
        if(depth>128)throw Text("Native inheritance depth exceeds 128");for(const auto& old:chain)if(old.Equals(native))return;const auto* record=Record(native);if(!record)return;for(const auto& base:(*record)["bases"].Items)if(base.I("access")==1)BaseChain(base.S("name"),chain,depth+1);chain.Add(native);
    }
    Text NativeClasses(const Array<Text>& options,Json& summary)
    {
        Text source("// Generated native class blueprint bases. Do not edit.\n");summary=Json::Arr();
        for(const auto& option:options)
        {
            const char* equal=strchr(option.CStr(),'=');Text native=equal?option.Substring(0,size_t(equal-option.CStr())):option;Text alias=equal?Text(equal+1):ShortName(Replace(native,Text("::"),Text(".")));const auto* record=Record(native);if(!record)throw Text("Native class not found in reflection roots: ")+native;if(!Ident(alias))throw Text("Invalid native blueprint alias: ")+alias;Array<Text> chain;BaseChain(native,chain);Array<Text> constructors,copies;Json events=Json::Obj(),lifecycle=Json::Arr();
            for(const auto& owner:chain)for(const auto& f:Data["functions"].Items)if(f.S("owner").Equals(owner)&&One(f.S("kind"),"Constructor|Destructor")){Json item=Json::Obj();item["signature"]=f["signature"];item["flags"]=f["flags"];item["access"]=f["access"];item["reason"]=f["reason"];lifecycle.Add(item);}
            for(const auto& owner:chain)for(const auto& declaration:Accepted)
            {
                const auto& f=Data["functions"].Items[declaration.Function];if(!f.S("owner").Equals(owner))continue;
                if(Eq(f.S("kind"),"Constructor"))
                {if(!owner.Equals(native))continue;if(f.I("flags")&V::CopyConstructor){copies.Add("[NativeCppCopyConstructor("+Quote(f.S("signature"))+")]\nnode Copy(in const "+DefaultNamespace+".__Native_"+alias+"& source) {}");continue;}if(f.I("flags")&V::MoveConstructor)continue;constructors.Add("[NativeCppConstructor("+Quote(f.S("signature"))+")]\nnode Make("+declaration.ConstructorPins+") {}");}
                else if(Eq(f.S("kind"),"CXXMethod")&&!(f.I("flags")&V::Static)&&!One(f["result"]["layers"].Items[0].S("kind"),"LValueReference|RValueReference"))
                {Text key=f.S("name")+"(";for(const auto& p:f["params"].Items)key.Append(p["type"].S("canonical")+",");key.Append(")");events[key.CStr()]=Json::Str(CallbackAttribute(f)+"[External(\"C++\", "+Quote(f.S("signature"))+")]\nevent "+declaration.Name+"("+declaration.Receiverless+");");}
            }
            if(!copies.Count()&&(*record)["lifecycle"].B("copyConstructible"))copies.Add("[NativeCppCopyConstructor("+Quote(native)+")]\nnode Copy(in const "+DefaultNamespace+".__Native_"+alias+"& source) {}");Text parent="__Native_"+alias;
            source.Append("[Namespace("+Quote(DefaultNamespace)+"), NativeCppType("+Quote(native)+"), NativeCppHeader("+Quote((*record)["source"].S("file"))+")]\ngraph "+parent+" {}\n\n[Namespace("+Quote(DefaultNamespace)+")]\nblueprint "+alias+" : "+DefaultNamespace+"."+parent+"\n{\n");
            const auto append=[&](const Text& declaration){source.Append("    "+Replace(declaration,Text("\n"),Text("\n    "))+"\n\n");};for(const auto& c:constructors)append(c);for(const auto& c:copies)append(c);for(const auto& event:events.Items)append(event.Value);append(Text("[NativeCppDestructor]\nnode Destroy() {}"));source.Append("}\n\n");Json item=Json::Obj();item["native"]=Json::Str(native);item["blueprint"]=Json::Str(DefaultNamespace+"."+alias);item["nativeBases"]=Json::Arr();for(const auto& base:chain)item["nativeBases"].Add(Json::Str(base));item["methods"]=Json::Int(events.Items.Count());item["constructors"]=Json::Int(constructors.Count());item["lifecycle"]=lifecycle;item["availability"]=(*record)["lifecycle"];summary.Add(item);
        }return source;
    }
};
}
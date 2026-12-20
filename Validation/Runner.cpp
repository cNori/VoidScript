#include "Core/Graph/CppGenerator.h"
#include "Core/Graph/TemplateExpander.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Core/Runtime/GraphObjectStorage.h"
#include "Core/StandardLibrary.h"
#include "Diagnostic.h"
#include "Cases.h"
#include "InvalidCases.h"
#include "MetadataChecks.h"
#include "TagChecks.h"
#include "AttributeChecks.h"
#include "NativeBindingChecks.h"
#include "Core/Runtime/ReflectionServices.h"
#include <stdio.h>
#include <limits.h>
#include <string.h>
using Text=AssemblyProgram::Text;
using namespace VoidScriptRuntime;

static bool Read(const char* root,const char* relative,Text& output)
{
    char path[4096];if(snprintf(path,sizeof(path),"%s/%s",root,relative)>=int(sizeof(path)))return false;
    FILE* file=fopen(path,"rb");if(!file){fprintf(stderr,"Cannot open %s\n",path);return false;}
    char bytes[4096];size_t n;while((n=fread(bytes,1,sizeof(bytes),file)))output.Append(bytes,n);
    const bool okay=!ferror(file);fclose(file);return okay;
}
// Standalone math tests deliberately mirror the generated public data fields.
// They do not claim to test Flax's native ABI or native call adapters.
static bool UILayoutTypes(const char* root,Text& output)
{
    Text generated;if(!Read(root,"Source/VoidScript/Host/Generated/FlaxRender2D.VoidScript",generated))return false;
    output.Append("namespace FlaxEngine\n{\n");
    const char* names[]={"Float2","Rectangle"};
    for(const char* name:names)
    {
        char needle[80];snprintf(needle,sizeof(needle),"struct %s\n",name);
        const char* start=strstr(generated.CStr(),needle);
        if(!start){fprintf(stderr,"Missing generated Flax math type: %s\n",name);return false;}
        const char* body=strchr(start,'{');if(!body)return false;
        int depth=1;const char* end=body+1;
        for(;*end&&depth;++end){if(*end=='{')++depth;else if(*end=='}')--depth;}
        if(depth)return false;
        output.Append(start,size_t(end-start));output.Append("\n");
    }
    output.Append("}\n");
    output.Append(R"VS(
namespace FlaxEngine
{
    struct Color { float R; float G; float B; float A; }
    library Color
    {
        asm Make(in float r,in float g,in float b,in float a,out FlaxEngine.Color value) pure
        { load r0,r;store r0,value.R;load r0,g;store r0,value.G;load r0,b;store r0,value.B;load r0,a;store r0,value.A;ret; }
    }
    library Render2D
    {
        asm PushClip(in FlaxEngine.Rectangle bounds){ret;}
        asm PopClip(){ret;}
        asm FillRectangle(in FlaxEngine.Rectangle bounds,in FlaxEngine.Color color){ret;}
        asm DrawRectangle(in FlaxEngine.Rectangle bounds,in FlaxEngine.Color color,in float thickness){ret;}
    }
}
namespace VoidScript
{
    library Screen
    {
        asm Glyph(in int code,in float x,in float y,in float scale,in float r,in float g,in float b,in float a){ret;}
        asm Number(in int number,in float x,in float y,in float scale,in float r,in float g,in float b,in float a){ret;}
    }
})VS");return true;
}
static bool Write(const char* path,const Text& value)
{
    FILE* file=fopen(path,"wb");if(!file){fprintf(stderr,"Cannot write %s\n",path);return false;}
    const bool written=fwrite(value.CStr(),1,value.Length(),file)==value.Length();
    const bool closed=fclose(file)==0;return written&&closed;
}
static void Diagnostics()
{
    for(size_t n=0;n<Diagnostic::Count();++n)fprintf(stderr,"%s\n",Diagnostic::Get(n).CStr());
}
// Runtime vtables contain event contracts. Build ordinary target signatures from
// the actual lowered parameters; do not pretend VM targets have native invokers.
static bool CallableSignature(ModuleInstance& vm,const NodeLowerer::Module& module,const char* owner,const char* name,VE_TypeInfo::Node& output,VE_TypeInfo::Parameter (&parameters)[2])
{
    for(const auto& function:module.Functions)if(function.Owner.Equals(Text(owner))&&function.Name.Equals(Text(name)))
    {
        if(function.Parameters.Count()!=2)return false;
        output.Name=name;output.Kind=VE_TypeInfo::NodeKind::Assembly;
        for(size_t n=0;n<2;++n)
        {
            const auto& input=function.Parameters[n];
            parameters[n].Value.Type=vm.FindType(input.Type.Name.CStr());
            parameters[n].Value.Qualifiers=(input.IsReadOnly?VE_TypeInfo::Const:0)|(input.IsReference?VE_TypeInfo::Reference:0);
            parameters[n].Flow=input.IsOutput?VE_TypeInfo::Direction::Out:VE_TypeInfo::Direction::In;
            if(!parameters[n].Value.Type)return false;
        }
        output.Parameters={parameters,2};return true;
    }
    return false;
}
static bool InterfaceVM(ModuleInstance& vm,const NodeLowerer::Module& module)
{
    const auto* contract=vm.FindType("ValidationIValue");const auto* combined=vm.FindType("ValidationICombined");const auto* worker=vm.FindType("ValidationWorker");
    if(!ValidationRequire(contract&&combined&&worker,"interface.runtime_type_metadata"))return false;
    if(!ValidateInterfaceMetadata(*contract,*combined,*worker))return false;
    if(vm.Invoke("InterfaceCases","Prepare")!=ExecutionState::Completed){fprintf(stderr,"%s\n",vm.Error().CStr());return false;}
    const auto storage=vm.Storage("InterfaceCases_First"),otherStorage=vm.Storage("InterfaceCases_Second");
    if(!ValidationRequire(storage.Address&&otherStorage.Address,"interface.graph_storage"))return false;
    auto& first=*static_cast<GraphLifetime::Reference*>(storage.Address);auto& second=*static_cast<GraphLifetime::Reference*>(otherStorage.Address);
    auto& events=GraphObjectStorage::Events(first.__Object);auto& other=GraphObjectStorage::Events(second.__Object);
    const auto slot=events.Find(*contract,"Transform");
    VE_TypeInfo::Node triple,wrong;VE_TypeInfo::Parameter triplePins[2],wrongPins[2];
    if(!ValidationRequire(CallableSignature(vm,module,"ValidationWorker","Triple",triple,triplePins)&&CallableSignature(vm,module,"ValidationWorker","Wrong",wrong,wrongPins),"interface.resolved_callable_signatures"))return false;
    struct Context {ModuleInstance* VM;uintptr_t Object;} context{&vm,first.Identity()};
    auto invoke=[](void* data,void* const* args,size_t count)->bool{auto* target=static_cast<Context*>(data);return target->VM->InvokeGraph(target->Object,"Triple",args,count)==ExecutionState::Completed;};
    int input=5,result=-1;void* args[]={&input,&result};
    if(!ValidationRequire(!events.Invoke(slot,args,2),"interface.unbound_is_not_callable"))return false;
    if(!ValidationRequire(events.Bind(slot,triple,invoke,&context),"interface.bind_vm_graph_method"))return false;
    if(!ValidationRequire(events.Invoke(slot,args,2)&&result==15,"interface.vm_dispatch_result_15"))return false;
    if(!ValidationRequire(!other.Invoke(slot,args,2),"interface.bindings_are_per_instance"))return false;
    if(!ValidationRequire(!events.Bind(slot,wrong,invoke,&context),"interface.reject_signature_mismatch"))return false;
    result=-1;
    if(!ValidationRequire(events.Invoke(slot,args,2)&&result==15,"interface.failed_bind_preserves_target"))return false;
    void* badArgs[]={&input,nullptr};
    if(!ValidationRequire(!events.Invoke(slot,args,1)&&!events.Invoke(slot,badArgs,2),"interface.reject_bad_arguments"))return false;
    if(!ValidationRequire(events.Unbind(slot)&&!events.Invoke(slot,args,2),"interface.unbind"))return false;
    VE_TypeInfo::Node target;VE_TypeInfo::Parameter targetPins[2];
    if(!ValidationRequire(CallableSignature(vm,module,"InterfaceCases","Double",target,targetPins),"interface.library_callable_signature"))return false;
    auto libraryCall=[](void* data,void* const* args,size_t count)->bool{return static_cast<ModuleInstance*>(data)->Invoke("InterfaceCases","Double",args,count)==ExecutionState::Completed;};
    if(!ValidationRequire(events.Bind(slot,target,libraryCall,&vm)&&events.Invoke(slot,args,2)&&result==10,"interface.bind_library_target_result_10"))return false;
    if(vm.Invoke("InterfaceCases","Cleanup")!=ExecutionState::Completed){fprintf(stderr,"%s\n",vm.Error().CStr());return false;}
    puts("PASS VM interface schema and dispatch");return true;
}

static bool RejectInvalid(const char* root,const Text& standard)
{
    for(const auto& test:InvalidValidationCases)
    {
        char relative[512];snprintf(relative,sizeof(relative),"Validation/Invalid/%s.VoidScript",test.File);
        Text input;if(!Read(root,relative,input))return false;
        Diagnostic::Clear();Source parsed;parsed.Parshe(input);
        const bool parseError=parsed.HasErrors();
        if(parseError!=test.ParseError){fprintf(stderr,"FAIL invalid %s: expected %s rejection, parser error=%d\n",test.File,test.ParseError?"parser":"semantic",parseError);Diagnostics();return false;}
        Text message;
        if(parseError){for(size_t n=0;n<Diagnostic::Count();++n)message.Append(Diagnostic::Get(n));}
        else
        {
            auto source=StandardLibrary::Compose(parsed,standard);
            for(int optimized=0;optimized<2;++optimized)
            {
                auto module=NodeLowerer::LowerModule(source,optimized!=0);
                if(module.Success){fprintf(stderr,"FAIL invalid %s accepted (%s)\n",test.File,optimized?"optimized":"unoptimized");return false;}
                if(!strstr(module.Error.CStr(),test.Diagnostic)){fprintf(stderr,"FAIL invalid %s wrong diagnostic: %s\n",test.File,module.Error.CStr());return false;}
                message=module.Error;
            }
        }
        if(!strstr(message.CStr(),test.Diagnostic)){fprintf(stderr,"FAIL invalid %s wrong diagnostic: %s\n",test.File,message.CStr());return false;}
        printf("PASS reject %s (%s: %s)\n",test.File,test.ParseError?"parse":"semantic",test.Diagnostic);
    }
    return true;
}
int main(int argc,char** argv)
{
    setvbuf(stdout,nullptr,_IONBF,0);
    if(argc!=2){fprintf(stderr,"Usage: LanguageValidator REPOSITORY_ROOT\n");return 2;}
    if(!AttributeValidationChecks()||!ValidateSourceRecords())return 1;
    Source namespaceProbe;namespaceProbe.Parshe(Text("namespace Services { struct Data { int Value; } }\nusing Ser"));
    const IContainer* recovered=nullptr;for(const auto& item:namespaceProbe.Anchors)if(const auto* value=dynamic_cast<const IContainer*>(item.Get()))recovered=value;
    if(!ValidationRequire(recovered&&DeclarationNames::Qualify(*recovered,Text()).Equals(Text("Services.Data")),"source.namespace_recovery_before_incomplete_using"))return 1;
    Text text,standard;if(!Read(argv[1],"Validation/Language.VoidScript",text)||!Read(argv[1],"Content/Standard/Standard.VoidScript",standard))return 2;
    Text mathTypes;if(!UILayoutTypes(argv[1],mathTypes))return 2;mathTypes.Append(text);text=mathTypes;
    Text layout,layoutCases;if(!Read(argv[1],"Content/VE_UILayer/Layout.VoidScript",layout)||!Read(argv[1],"Validation/UILayout.VoidScript",layoutCases))return 2;
    text.Append("\n");text.Append(layout);text.Append("\n");text.Append(layoutCases);
    Text unions;if(!Read(argv[1],"Validation/Union.VoidScript",unions))return 2;text.Append("\n");text.Append(unions);
    Text vectorProperties,swizzleCases;if(!Read(argv[1],"Content/VE_UILayer/Blueprints/Vector2Properties.VoidScript",vectorProperties)||!Read(argv[1],"Validation/Swizzle.VoidScript",swizzleCases))return 2;text.Append("\n");text.Append(vectorProperties);text.Append("\n");text.Append(swizzleCases);
    const char* brushFiles[]={"Content/VE_UILayer/Data/Margin.VoidScript","Content/VE_UILayer/Data/PaintContext.VoidScript","Content/VE_UILayer/Interfaces/IBrush.VoidScript","Content/VE_UILayer/Brushes/BrushSettings.VoidScript","Content/VE_UILayer/Brushes/ScriptableBrush.VoidScript","Content/VE_UILayer/Assets/EditorBrushes.VoidScript","Validation/BrushAssets.VoidScript"};
    // Keep file-scoped namespaces scoped to their physical asset/source file.
    for(const char* path:brushFiles){Text input;if(!Read(argv[1],path,input))return 2;Source file;file.Parshe(input);if(file.HasErrors()){Diagnostics();return 1;}Text content=input;if(!file.FileNamespace.IsEmpty()){Text header("namespace ");header.Append(file.FileNamespace);header.Append(";");const char* declaration=strstr(input.CStr(),header.CStr());if(!declaration)return 2;const char* begin=declaration+header.Length()-1;content=Text("namespace ");content.Append(file.FileNamespace);content.Append("\n{\n");content.Append(begin+1);content.Append("\n}\n");}text.Append("\n");text.Append(content);}
    const char* assetFiles[]={"Source/VoidScript/Core/Runtime/Generated/RuntimeReflection.VoidScript","Content/Standard/ScriptableAsset.VoidScript","Validation/ScriptableAssets.VoidScript"};
    for(const char* path:assetFiles){Text input;if(!Read(argv[1],path,input))return 2;text.Append("\n");text.Append(input);}
    Text attributeUses;if(!Read(argv[1],"Validation/AttributeUsage.VoidScript",attributeUses))return 2;text.Append("\n");text.Append(attributeUses);
    Text tagDefinitions;if(!Read(argv[1],"Validation/TagDefinitions.VoidScript",tagDefinitions))return 2;text.Append("\n");text.Append(tagDefinitions);
    Diagnostic::Clear();Source parsed;parsed.Parshe(text);
    if(parsed.HasErrors()){Diagnostics();return 1;}
    if(!ValidationRequire(parsed.Generate().Equals(text),"source.lossless_round_trip"))return 1;
    if(!ValidateTagDefinitions(parsed))return 1;
    auto source=StandardLibrary::Compose(parsed,standard);
    Text nativeError;if(!ValidationNativeBindings().Project(source,nativeError)){fprintf(stderr,"NATIVE PROJECTION FAIL: %s\n",nativeError.CStr());return 1;}
    for(int optimized=0;optimized<2;++optimized)
    {
        printf("VALIDATE VM %s\n",optimized?"optimized":"unoptimized");
        auto module=NodeLowerer::LowerModule(source,optimized!=0);
        if(!module.Success){fprintf(stderr,"LOWERING FAIL: %s\n",module.Error.CStr());Diagnostics();return 1;}
        if(!ValidationRequire(parsed.Generate().Equals(text),"source.lowering_does_not_rewrite_fixture"))return 1;
        if(!Write(optimized?"LanguageOptimized.VoidAssembly":"LanguageRaw.VoidAssembly",module.Generate()))return 2;
        ModuleInstance vm;if(!vm.Bind(module,source,ValidationNativeResolver)){fprintf(stderr,"BIND FAIL: %s\n",vm.Error().CStr());return 1;}
        const auto* propertyOwner=vm.FindType("ValidationPropertyOwner");if(!ValidationRequire(propertyOwner&&propertyOwner->PayloadSize==16&&propertyOwner->Fields.Count==2,"blueprint.vector_data_inline_no_extra_graph"))return 1;
        if(!ValidateAssetMetadata(vm.FindType("SnapshotData"),vm.FindType("UI.ScriptableBrush")))return 1;
        const auto* word=vm.FindType("ValidationWord");const auto* wide=vm.FindType("ValidationWide");
        if(!ValidationRequire(word&&wide&&(word->Flags&VE_TypeInfo::Union)&&(wide->Flags&VE_TypeInfo::Union)&&word->Size==4&&word->Alignment==4&&wide->Size==8&&wide->Alignment==8,"union.layout_metadata"))return 1;
        const auto fieldOffset=[](const VE_TypeInfo* type,const char* name,size_t expected){const auto* field=type?type->FindField(name):nullptr;return field&&field->HasOffset&&field->Offset==expected;};
        const auto* mixed=vm.FindType("ValidationMixedUnion");const auto* two=vm.FindType("ValidationTwoUnions");
        if(!ValidationRequire(mixed&&two&&mixed->Size==12&&mixed->Alignment==4&&fieldOffset(mixed,"Bits",4)&&fieldOffset(mixed,"Number",4)&&fieldOffset(mixed,"Suffix",8)&&two->Size==16&&two->Alignment==8&&fieldOffset(two,"C",8)&&fieldOffset(two,"D",8),"union.mixed_and_multiple_groups"))return 1;
        for(const auto& field:word->Fields)if(!ValidationRequire(field.HasOffset&&field.Offset==0,"union.overlapping_offsets"))return 1;
        for(const auto& test:ValidationCases)
        {
            for(int repeat=0;repeat<2;++repeat)
            {
                int result=INT_MIN;void* args[]={&result};
                if(vm.Invoke(test.Owner,test.Method,args,1)!=ExecutionState::Completed){fprintf(stderr,"FAIL VM %s.%s: %s\n",test.Owner,test.Method,vm.Error().CStr());return 1;}
                if(result!=test.Expected){void* detail=ReflectionServices::LastError();fprintf(stderr,"REFLECTION ERROR: %s\n",static_cast<const char*>(ReflectionServices::TextData(detail)));ReflectionServices::ReleaseText(detail);fprintf(stderr,"FAIL VM %s.%s repeat=%d expected=%d actual=%d\n",test.Owner,test.Method,repeat,test.Expected,result);return 1;}
            }
            printf("PASS VM %s.%s = %d\n",test.Owner,test.Method,test.Expected);
        }
        if(!InterfaceVM(vm,module))return 1;
        CppGenerator::Options options;options.Native=ValidationNativeResolver;options.EmitProgramMain=false;options.FullyOptimize=optimized!=0;
        auto cpp=CppGenerator::Generate(module,source,options);
        if(!cpp.Success){fprintf(stderr,"CPP GENERATION FAIL: %s\n",cpp.Error.CStr());return 1;}
        Text driver=cpp.Source;driver.Append("\n#include \"Cases.h\"\nstatic void (*ValidationFunctions[])(int32_t&) = {\n");
        for(const auto& test:ValidationCases){driver.Append(" &VoidScriptGenerated::");driver.Append(test.Owner);driver.Append("_2E");driver.Append(test.Method);driver.Append(",\n");}
        driver.Append("};\n#include \"NativeChecks.inl\"\n");
        if(!Write(optimized?"LanguageFull.cpp":"LanguageAll.cpp",driver))return 2;
    }
    if(!RejectInvalid(argv[1],standard))return 1;
    puts("LANGUAGE_VM_PASS; compile and run BOTH generated C++ drivers to finish validation");return 0;
}

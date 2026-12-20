#include "Core/Graph/Lowering.h"
#include "Core/Graph/CppGenerator.h"
#include "Core/Text/SourceImports.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Core/StandardLibrary.h"
#include "Diagnostic.h"
#include "../NativeBindingChecks.h"
#include <fstream>
#include <string>
#include <thread>
#include <chrono>
#include <process.h>
#include <stdio.h>
using Text=AssemblyProgram::Text;
std::string read(const char* p){std::ifstream f(p);return std::string((std::istreambuf_iterator<char>(f)),{});}
int main(){
std::thread([]{std::this_thread::sleep_for(std::chrono::seconds(420));puts("DESIGNER_CHECK_TIMEOUT");_exit(124);}).detach();
setvbuf(stdout,nullptr,_IONBF,0);
SourceImports::Host host;
host.Resolve=[](void*,const Text& from,const Text& request,Text& out){std::string p=request.CStr();if(p.find(':')==std::string::npos)p=std::string(from.CStr()).substr(0,std::string(from.CStr()).find_last_of("/\\")+1)+p;char full[4096];_fullpath(full,p.c_str(),sizeof(full));std::ifstream f(full);if(!f)return false;out=Text(full);return true;};
host.Read=[](void*,const Text& path,Text& out){auto text=read(path.CStr());out=Text(text.c_str());return !text.empty();};
Source source;Text error;SourceImports::Array<Text> files;char full[4096];_fullpath(full,"Validation/UIDesigner.VoidScript",sizeof(full));
puts("parse actual UI imports");
if(!SourceImports::Load(Text(read(full).c_str()),Text(full),host,source,files,error)){puts(error.CStr());return 2;}
source=StandardLibrary::Compose(source,Text(read("Content/Standard/Standard.VoidScript").c_str()));
source=StandardLibrary::Compose(source,Text(read("Source/VoidScript/Core/Runtime/Generated/RuntimeReflection.VoidScript").c_str()));
source=StandardLibrary::Compose(source,Text(R"VS(
namespace FlaxEngine {
struct Float2{float X;float Y;}
struct Rectangle{FlaxEngine.Float2 Location;FlaxEngine.Float2 Size;}
struct Color{float R;float G;float B;float A;}
library Color {asm Make(in float r,in float g,in float b,in float a,out FlaxEngine.Color value) pure {load r0,r;store r0,value.R;load r0,g;store r0,value.G;load r0,b;store r0,value.B;load r0,a;store r0,value.A;ret;}}
library Rectangle {asm Make(in float x,in float y,in float w,in float h,out FlaxEngine.Rectangle value) pure {load r0,x;store r0,value.Location.X;load r0,y;store r0,value.Location.Y;load r0,w;store r0,value.Size.X;load r0,h;store r0,value.Size.Y;ret;}}
library Render2D {
asm PushClip(in FlaxEngine.Rectangle bounds){ret;}
asm PopClip(){ret;}
asm FillRectangle(in const FlaxEngine.Rectangle& bounds,in const FlaxEngine.Color& color){load r0,DrawLog.Rectangles;add r0,r0,1;store r0,DrawLog.Rectangles;load r0,bounds.Size.X;store r0,DrawLog.Width;ret;}
asm DrawRectangle(in FlaxEngine.Rectangle bounds,in FlaxEngine.Color color,in float thickness){ret;}
}
}
namespace VoidScript {library Screen {
asm Glyph(in int code,in float x,in float y,in float scale,in float r,in float g,in float b,in float a){ret;}
asm Number(in int number,in float x,in float y,in float scale,in float r,in float g,in float b,in float a){ret;}
}}
library DrawLog {int Rectangles;float Width;node Reset(){int.Assign(Rectangles,0);float.Assign(Width,0.0f);}}
)VS"));
Text projectionError;if(!ValidationNativeBindings().Project(source,projectionError)){puts(projectionError.CStr());return 9;}
const char* tests[]={"Layout","Hierarchy","Inspector","Preview"};
for(int optimized=0;optimized<2;++optimized){
printf("lower widgets optimized=%d\n",optimized);
auto module=NodeLowerer::LowerModule(source,optimized!=0);
if(!module.Success){puts(module.Error.CStr());return 3;}
std::ofstream("Cache/UIRuntime/DesignerLowered.VoidAssembly")<<module.Generate().CStr();printf("functions=%zu\n",module.Functions.Count());
VoidScriptRuntime::ModuleInstance vm;if(!vm.Bind(module,source,ValidationNativeResolver)){puts(vm.Error().CStr());return 4;}
puts("DESIGNER_START");if(vm.Invoke("DesignerCases","Start",nullptr,0)!=VoidScriptRuntime::ExecutionState::Completed){puts(vm.Error().CStr());return 7;}puts("DESIGNER_READY");
for(const char* name:tests){int value=-1;void* args[]={&value};auto state=vm.Invoke("DesignerCases",name,args,1);printf("WIDGET %s optimized=%d state=%d result=%d %s\n",name,optimized,int(state),value,vm.Error().CStr());if(state!=VoidScriptRuntime::ExecutionState::Completed||value!=0){
std::ofstream("Cache/UIRuntime/DesignerFailure.VoidAssembly")<<module.Generate().CStr();
auto root=vm.Storage("DesignerCases_Tree");if(root.Address){auto id=static_cast<VoidScriptRuntime::GraphLifetime::Reference*>(root.Address)->Identity();auto focus=vm.Member(id,"Focused");auto chars=vm.Member(id,"Characters");auto elements=vm.Member(id,"Elements");if(chars.Address){auto cid=static_cast<VoidScriptRuntime::GraphLifetime::Reference*>(chars.Address)->Identity();auto count=vm.Member(cid,"Size");if(count.Address)printf("CHAR_COUNT=%llu\n",*(unsigned long long*)count.Address);}if(elements.Address&&focus.Address&&*(int*)focus.Address>=0){auto eid=static_cast<VoidScriptRuntime::GraphLifetime::Reference*>(elements.Address)->Identity();auto data=vm.Member(eid,"Data");auto* type=vm.FindType("UI.WidgetRecord");if(data.Address&&type){auto* record=*(char**)data.Address+*(int*)focus.Address*type->Size;for(const char* field:{"TextStart","TextCount","Caret","Kind"}){auto* f=type->FindField(field);if(f)printf("RECORD %s=%d\n",field,*(int*)(record+f->Offset));}}}}
return 5;}}
if(vm.Invoke("DesignerCases","Stop",nullptr,0)!=VoidScriptRuntime::ExecutionState::Completed || vm.Error().Length()){puts(vm.Error().CStr());return 8;}
CppGenerator::Options options;options.Native=ValidationNativeResolver;options.EmitProgramMain=false;options.FullyOptimize=optimized!=0;
auto cpp=CppGenerator::Generate(module,source,options);if(!cpp.Success){puts(cpp.Error.CStr());return 6;}
std::string output=cpp.Source.CStr();output+="\nint main(){VoidScriptGenerated::DesignerCases_2EStart();int result=-1;\n";for(const char* name:tests){output+="VoidScriptGenerated::DesignerCases_2E";output+=name;output+="(result);if(result)return result;\n";}output+="VoidScriptGenerated::DesignerCases_2EStop();puts(\"DESIGNER_NATIVE_PASS\");return 0;}\n";
std::ofstream(std::string("Cache/UIRuntime/DesignerGenerated")+char('0'+optimized)+".cpp")<<output;
}
puts("DESIGNER_VM_PASS");return 0;
}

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
Source source;Text error;SourceImports::Array<Text> files;char full[4096];_fullpath(full,"Validation/UIDesignerPerf.VoidScript",sizeof(full));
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

auto module=NodeLowerer::LowerModule(source,true);if(!module.Success){puts(module.Error.CStr());return 3;}
VoidScriptRuntime::ModuleInstance vm;if(!vm.Bind(module,source,ValidationNativeResolver)){puts(vm.Error().CStr());return 4;}
const auto run=[&](const char* name){auto start=std::chrono::steady_clock::now();auto result=vm.Invoke("DesignerPerfCases",name,nullptr,0);printf("PERF %s %.3f ms state=%d %s\n",name,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count(),int(result),vm.Error().CStr());return result==VoidScriptRuntime::ExecutionState::Completed;};
if(!run("Start"))return 5;
for(const char* name:{"Arrange","Grid","ChromePaint","PreviewPaint","Frame","Frame"})if(!run(name))return 6;
run("Stop");return 0;}
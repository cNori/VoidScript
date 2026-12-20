#include "Core/Graph/Lowering.h"
#include "Core/Graph/CppGenerator.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Core/StandardLibrary.h"
#include "Diagnostic.h"
#include <fstream>
#include <string>
#include <set>
#include <stdio.h>
#include <stdlib.h>
#include <thread>
#include <chrono>
#include <atomic>
using Text=AssemblyProgram::Text;
std::string read(const std::string& p){std::ifstream f(p);return std::string((std::istreambuf_iterator<char>(f)),{});}
std::set<std::string> seen;
std::string gather(const std::string& path){char full[4096];_fullpath(full,path.c_str(),sizeof(full));std::string p=full;if(!seen.insert(p).second)return {};auto raw=read(p);std::string includes,body;size_t pos=0;while(pos<raw.size()){auto end=raw.find('\n',pos);if(end==std::string::npos)end=raw.size();auto line=raw.substr(pos,end-pos);if(line.find("#include")==0){auto a=line.find('"'),b=line.find('"',a+1);includes+=gather(p.substr(0,p.find_last_of("/\\")+1)+line.substr(a+1,b-a-1));}else body+=line+"\n";pos=end+1;}auto ns=body.find("namespace UI;");if(ns!=std::string::npos){body.replace(ns,13,"namespace UI {");body+="\n}\n";}return includes+body;}
#include "InputSource.h"
int main(){std::thread([]{std::this_thread::sleep_for(std::chrono::seconds(60));puts("TOTAL_TIME_BUDGET_EXCEEDED");_exit(124);}).detach();setvbuf(stdout,nullptr,_IONBF,0);std::string fake=R"VS(
namespace FlaxEngine {struct Float2{float X;float Y;}struct Rectangle{Float2 Location;Float2 Size;}struct Color{float R;float G;float B;float A;}
library Color {asm Make(in float r,in float g,in float b,in float a,out FlaxEngine.Color value) pure {load r0,r;store r0,value.R;load r0,g;store r0,value.G;load r0,b;store r0,value.B;load r0,a;store r0,value.A;ret;}}
library Rectangle {asm Make(in float x,in float y,in float w,in float h,out FlaxEngine.Rectangle value) pure {load r0,x;store r0,value.Location.X;load r0,y;store r0,value.Location.Y;load r0,w;store r0,value.Size.X;load r0,h;store r0,value.Size.Y;ret;}}
library Render2D {asm PushClip(in FlaxEngine.Rectangle bounds){ret;}asm PopClip(){ret;}asm FillRectangle(in FlaxEngine.Rectangle bounds,in FlaxEngine.Color color){ret;}asm DrawRectangle(in FlaxEngine.Rectangle bounds,in FlaxEngine.Color color,in float thickness){ret;}}}
namespace VoidScript {library Screen {asm Glyph(in int code,in float x,in float y,in float scale,in float r,in float g,in float b,in float a){ret;}asm Number(in int number,in float x,in float y,in float scale,in float r,in float g,in float b,in float a){ret;}}}
)VS";puts("parse");Source source;source.Parshe(Text((fake+coreSource()).c_str()));if(source.HasErrors()){for(size_t n=0;n<Diagnostic::Count();++n)puts(Diagnostic::Get(n).CStr());return 2;}auto all=StandardLibrary::Compose(source,Text(read("Content/Standard/Standard.VoidScript").c_str()));puts("lower raw");auto module=NodeLowerer::LowerModule(all,false);if(!module.Success){puts(module.Error.CStr());return 3;}puts("bind");VoidScriptRuntime::ModuleInstance vm;if(!vm.Bind(module,all,nullptr)){puts(vm.Error().CStr());return 4;}std::atomic<bool> done(false);std::thread watchdog([&]{for(int n=0;n<400&&!done;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));if(!done){puts("TIME_BUDGET_EXCEEDED");_exit(124);}});
auto first=vm.Invoke("WidgetTreeChecks","Setup",nullptr,0);puts("SETUP_DONE");int result=-1;void* args[]={&result};auto state=vm.Invoke("WidgetTreeChecks","InputOnly",args,1);printf("INPUT_CHECK state=%d result=%d %s\n",int(state),result,vm.Error().CStr());done=true;watchdog.join();return state==VoidScriptRuntime::ExecutionState::Completed&&result==0?0:5;}


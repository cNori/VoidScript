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
#include "CoreSource.h"
int main(){std::thread([]{std::this_thread::sleep_for(std::chrono::seconds(60));puts("TOTAL_TIME_BUDGET_EXCEEDED");_exit(124);}).detach();setvbuf(stdout,nullptr,_IONBF,0);std::string fake=R"VS(
namespace FlaxEngine {struct Float2{float X;float Y;}struct Rectangle{Float2 Location;Float2 Size;}struct Color{float R;float G;float B;float A;}
library Color {asm Make(in float r,in float g,in float b,in float a,out FlaxEngine.Color value) pure {load r0,r;store r0,value.R;load r0,g;store r0,value.G;load r0,b;store r0,value.B;load r0,a;store r0,value.A;ret;}}
library Rectangle {asm Make(in float x,in float y,in float w,in float h,out FlaxEngine.Rectangle value) pure {load r0,x;store r0,value.Location.X;load r0,y;store r0,value.Location.Y;load r0,w;store r0,value.Size.X;load r0,h;store r0,value.Size.Y;ret;}}
library Render2D {asm PushClip(in FlaxEngine.Rectangle bounds){ret;}asm PopClip(){ret;}asm FillRectangle(in FlaxEngine.Rectangle bounds,in FlaxEngine.Color color){ret;}asm DrawRectangle(in FlaxEngine.Rectangle bounds,in FlaxEngine.Color color,in float thickness){ret;}}}
namespace VoidScript {library Screen {asm Glyph(in int code,in float x,in float y,in float scale,in float r,in float g,in float b,in float a){ret;}asm Number(in int number,in float x,in float y,in float scale,in float r,in float g,in float b,in float a){ret;}}}
)VS";puts("parse");Source source;source.Parshe(Text((fake+coreSource()).c_str()));if(source.HasErrors()){for(size_t n=0;n<Diagnostic::Count();++n)puts(Diagnostic::Get(n).CStr());return 2;}auto all=StandardLibrary::Compose(source,Text(read("Content/Standard/Standard.VoidScript").c_str()));puts("lower raw");auto module=NodeLowerer::LowerModule(all,false);if(!module.Success){puts(module.Error.CStr());return 3;}puts("bind");VoidScriptRuntime::ModuleInstance vm;if(!vm.Bind(module,all,nullptr)){puts(vm.Error().CStr());return 4;}std::atomic<bool> done(false);std::thread watchdog([&]{for(int n=0;n<400&&!done;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));if(!done){puts("TIME_BUDGET_EXCEEDED");_exit(124);}});
for(const char* step:{"Setup","AddOnly","OrderOnly","MeasureOnly","LayoutOnly"}){printf("RUN %s\n",step);auto stepStart=std::chrono::steady_clock::now();auto state=vm.Invoke("WidgetTreeChecks",step,nullptr,0);printf("DONE %s state=%d ms=%lld %s\n",step,int(state),(long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-stepStart).count(),vm.Error().CStr());if(!strcmp(step,"AddOnly")){auto root=vm.Storage("WidgetTreeChecks_Tree");if(root.Address){auto id=static_cast<VoidScriptRuntime::GraphLifetime::Reference*>(root.Address)->Identity();auto count=vm.Member(id,"Count");if(count.Address)printf("TREE_COUNT=%d\n",*static_cast<int*>(count.Address));auto pool=vm.Member(id,"Elements");if(pool.Address){auto pid=static_cast<VoidScriptRuntime::GraphLifetime::Reference*>(pool.Address)->Identity();auto size=vm.Member(pid,"Size");if(size.Address)printf("POOL_COUNT=%llu\n",*static_cast<unsigned long long*>(size.Address));}}}if(state!=VoidScriptRuntime::ExecutionState::Completed){done=true;watchdog.join();return 5;}}
auto root=vm.Storage("WidgetTreeChecks_Tree");if(!root.Address)return 6;
auto tree=static_cast<VoidScriptRuntime::GraphLifetime::Reference*>(root.Address)->Identity();
auto pool=vm.Member(tree,"Elements");if(!pool.Address)return 7;
auto pid=static_cast<VoidScriptRuntime::GraphLifetime::Reference*>(pool.Address)->Identity();
auto address=vm.Member(pid,"Data");const auto* record=vm.FindType("UI.WidgetRecord");if(!address.Address||!record)return 8;
auto* row=static_cast<unsigned char*>(*static_cast<void**>(address.Address))+record->Size;
auto* bounds=record->FindField("Bounds");auto* location=bounds->Value.Type->FindField("Location");auto* size=bounds->Value.Type->FindField("Size");
auto readFloat=[&](const VE_TypeInfo::Field* outer,const char* name){float result;auto* field=outer->Value.Type->FindField(name);memcpy(&result,row+bounds->Offset+outer->Offset+field->Offset,sizeof(result));return result;};
float x=readFloat(location,"X"),y=readFloat(location,"Y"),w=readFloat(size,"X"),h=readFloat(size,"Y");
printf("ARRANGED_RECT %.1f %.1f %.1f %.1f\n",x,y,w,h);
bool okay=x==10&&y==20&&w==300&&h==40;
auto begin=std::chrono::steady_clock::now();auto warm=vm.Invoke("WidgetTreeChecks","LayoutOnly",nullptr,0);printf("WARM_LAYOUT state=%d ms=%lld\n",int(warm),(long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-begin).count());
done=true;watchdog.join();return okay&&warm==VoidScriptRuntime::ExecutionState::Completed?0:9;}










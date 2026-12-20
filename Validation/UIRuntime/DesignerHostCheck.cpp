#include "Core/Graph/Lowering.h"
#include "Core/Graph/CppGenerator.h"
#include "Core/Text/SourceImports.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Core/StandardLibrary.h"
#include "Diagnostic.h"
#include <fstream>
#include <string>
#include <thread>
#include <chrono>
#include <process.h>
#include <stdio.h>
using Text=AssemblyProgram::Text;
std::string read(const char* p){std::ifstream f(p);return std::string((std::istreambuf_iterator<char>(f)),{});}
int main(){
std::thread([]{std::this_thread::sleep_for(std::chrono::seconds(180));puts("DESIGNER_CHECK_TIMEOUT");_exit(124);}).detach();
setvbuf(stdout,nullptr,_IONBF,0);
SourceImports::Host host;
host.Resolve=[](void*,const Text& from,const Text& request,Text& out){std::string p=request.CStr();if(p.find(':')==std::string::npos)p=std::string(from.CStr()).substr(0,std::string(from.CStr()).find_last_of("/\\")+1)+p;char full[4096];_fullpath(full,p.c_str(),sizeof(full));std::ifstream f(full);if(!f)return false;out=Text(full);return true;};
host.Read=[](void*,const Text& path,Text& out){auto text=read(path.CStr());out=Text(text.c_str());return !text.empty();};
Source source;Text error;SourceImports::Array<Text> files;char full[4096];_fullpath(full,"Content/Editor/UI/Designer.VoidScript",sizeof(full));
puts("parse actual UI imports");
if(!SourceImports::Load(Text(read(full).c_str()),Text(full),host,source,files,error)){puts(error.CStr());return 2;}
source=StandardLibrary::Compose(source,Text(read("Content/Standard/Standard.VoidScript").c_str()));
source=StandardLibrary::Compose(source,Text(read("Source/VoidScript/Core/Runtime/Generated/RuntimeReflection.VoidScript").c_str()));
source=StandardLibrary::Compose(source,Text(read("Source/VoidScript/Host/Generated/FlaxRender2D.VoidScript").c_str()));
auto module=NodeLowerer::LowerModule(source,true);if(!module.Success){puts(module.Error.CStr());return 3;}
printf("DESIGNER_HOST_LOWER_PASS functions=%zu\n",module.Functions.Count());return 0;}
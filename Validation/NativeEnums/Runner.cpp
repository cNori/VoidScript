#include "Core/Graph/Lowering.h"
#include "Core/Graph/CppGenerator.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Core/Runtime/NativeBindings.h"
#include "Core/StandardLibrary.h"
#include "Diagnostic.h"
#include <fstream>
#include <string>
#include <stdio.h>
#include <thread>
#include <chrono>
#include <process.h>
using Text=AssemblyProgram::Text;
extern "C" const VE_Reflect::Module* VE_Reflect_Get_EnumFixture();
std::string read(const char* path){std::ifstream f(path);return std::string((std::istreambuf_iterator<char>(f)),{});}
const VE_Reflect::Function* resolve(void* ctx,const AssemblyProgram::Callee& callee,Text& error){auto& b=*static_cast<VoidScriptRuntime::NativeBindings*>(ctx);VoidScriptRuntime::NativeBindingDiagnostic d;auto* f=b.Resolve(callee,d);if(!f)error=b.Describe(d);return f;}
int main(){std::thread([]{std::this_thread::sleep_for(std::chrono::seconds(60));_exit(124);}).detach();setvbuf(stdout,nullptr,_IONBF,0);
VoidScriptRuntime::NativeBindings bindings;bindings.AddModule(*VE_Reflect_Get_EnumFixture());
// Exact native enum identity is required, even for equal-width declarations.
for(int which=0;which<5;++which){
std::string raw="[NativeCppType(\"EnumFixture::MouseButton\")] enum Mouse : "+std::string(which==4?"uint":"int")+" { Left=1 }\n[NativeCppType(\"EnumFixture::OtherButton\")] enum Other : int { Left=1 }\nlibrary Probe { [External(\"C++\",\"EnumFixture::IsLeft(EnumFixture::MouseButton) -> bool [cc=1]\")] event Check(in "+std::string(which==0?"Mouse":which==1?"Other":which==2?"int":which==3?"const Mouse&":"Mouse")+" button,out bool value); }";
Source check;check.Parshe(Text(raw.c_str()));Text failure;bool projected=bindings.Project(check,failure);const NodeDeclaration* declaration=nullptr;
for(const auto& anchor:check.Anchors)if(const auto* c=dynamic_cast<const IContainer*>(anchor.Get()))for(const auto& child:c->Declarations)if(const auto* n=dynamic_cast<const NodeDeclaration*>(child.Get()))declaration=n;
AssemblyProgram::Callee callee;callee.Declaration=declaration;callee.DisplayName=Text("EnumFixture.IsLeft");VoidScriptRuntime::NativeBindingDiagnostic diagnostic;
bool accepted=projected&&bindings.Resolve(callee,diagnostic);if(accepted!=(which==0)){printf("ENUM_IDENTITY_CHECK_FAILED %d %s\n",which,failure.CStr());return 8;}
}puts("ENUM_IDENTITY_CHECKS 5 passed");
std::string text=read("Cache/NativeEnums/EnumFixture.VoidScript")+read("Validation/NativeEnums/Calls.VoidScript");
Source parsed;parsed.Parshe(Text(text.c_str()));if(parsed.HasErrors()){for(size_t n=0;n<Diagnostic::Count();++n)puts(Diagnostic::Get(n).CStr());return 2;}
auto source=StandardLibrary::Compose(parsed,Text(read("Content/Standard/Standard.VoidScript").c_str()));Text error;
if(!bindings.Project(source,error)){puts(error.CStr());return 3;}
for(int optimized=0;optimized<2;++optimized){
auto module=NodeLowerer::LowerModule(source,optimized!=0);if(!module.Success){puts(module.Error.CStr());return 4;}
VoidScriptRuntime::ModuleInstance vm;if(!vm.Bind(module,source,resolve,&bindings)){puts(vm.Error().CStr());return 5;}
bool result=false;void* args[]={&result};auto state=vm.Invoke("EnumChecks","Test",args,1);printf("ENUM_VM optimized=%d state=%d result=%d %s\n",optimized,int(state),result,vm.Error().CStr());if(!result||state!=VoidScriptRuntime::ExecutionState::Completed)return 6;
CppGenerator::Options options;options.Native=resolve;options.Context=&bindings;options.EmitProgramMain=false;auto cpp=CppGenerator::Generate(module,source,options);if(!cpp.Success){puts(cpp.Error.CStr());return 7;}
std::ofstream out(optimized?"Cache/NativeEnums/Generated1.cpp":"Cache/NativeEnums/Generated0.cpp");out<<cpp.Source.CStr()<<"\nint main(){bool result=false;VoidScriptGenerated::EnumChecks_2ETest(result);return result?0:1;}\n";puts("ENUM_CPP_GENERATED");}return 0;}

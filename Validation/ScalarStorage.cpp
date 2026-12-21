#include "Core/Graph/Lowering.h"
#include "Core/Graph/CppGenerator.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Core/StandardLibrary.h"
#include "Core/ASM/MemoryLayout.h"
#include "Diagnostic.h"
#include <assert.h>
#include <fstream>
#include <string>
#include <stdio.h>
using Text=AssemblyProgram::Text;
std::string read(const char* path){std::ifstream f(path);return std::string((std::istreambuf_iterator<char>(f)),{});}
int main(){
 TypeInfo t;assert(!TypeInfo::TryBuiltin("const_half",t));assert(TypeInfo::TryBuiltin("const half",t)&&t.IsLiteralType&&t.BitWidth()==16);
 Source parsed;parsed.Parshe(Text(R"VS(
struct ScalarHolder { int Value=41; }
graph ScalarGraph {
 half HalfValue=1.0h;
 int IntegerValue=37;
 ScalarHolder Holder;
 node Make(){}
 node Copy(in const ScalarGraph& source){}
 node Destroy(){}
 node Reset(){HalfValue.Make();int.Make(IntegerValue);int.Make(Holder.Value);}
}
library ScalarChecks {
 node HalfSum(out half result){half.Assign(result,half.Add(1.0h,2.0h));}
 node Local(out int result){local {int value=19;}int.Make(value);int.Assign(result,value);}
 node Instance(out int result){local {int value=21;}value.Make();int.Assign(result,value);}

}
)VS"));assert(!parsed.HasErrors());
 auto source=StandardLibrary::Compose(parsed,Text(read("Content/Standard/Standard.VoidScript").c_str()));
 if(source.HasErrors()){for(size_t n=0;n<Diagnostic::Count();++n)puts(Diagnostic::Get(n).CStr());return 2;}
 MemoryLayout::Info layout;assert(MemoryLayout::Get(TypeInfo::FromName("half"),&source,nullptr,layout)&&layout.Size==2);
 for(int optimized=0;optimized<2;++optimized){
  auto module=NodeLowerer::LowerModule(source,optimized!=0);if(!module.Success){puts(module.Error.CStr());return 3;}
  const auto display=module.Generate();assert(!strstr(display.CStr(),"const const ")&&!strstr(display.CStr(),"const_half"));
  for(const auto& container:module.Containers)if(container.Name.Equals(Text("half"))||container.Name.Equals(Text("double")))assert(container.Fields.Count()==0);
  VoidScriptRuntime::ModuleInstance vm;if(!vm.Bind(module,source)){puts(vm.Error().CStr());return 4;}
  for(const char* method:{"Local","Instance"}){int result=99;void* args[]={&result};if(vm.Invoke("ScalarChecks",method,args,1)!=VoidScriptRuntime::ExecutionState::Completed||result!=0){printf("%s: %d %s\n",method,result,vm.Error().CStr());return 5;}}
  unsigned short sum=0;void* halfArgs[]={&sum};assert(vm.Invoke("ScalarChecks","HalfSum",halfArgs,1)==VoidScriptRuntime::ExecutionState::Completed&&sum==0x4200);
  assert(vm.CreateRoot("ScalarGraph"));if(vm.InvokeObject(*vm.Root(),"Reset")!=VoidScriptRuntime::ExecutionState::Completed){puts(vm.Error().CStr());return 6;}
  auto half=vm.Member(vm.Root()->Identity(),"HalfValue");auto integer=vm.Member(vm.Root()->Identity(),"IntegerValue");
  assert(half.Address&&half.Size==2&&*static_cast<unsigned short*>(half.Address)==0);
  assert(integer.Address&&integer.Size==4&&*static_cast<int*>(integer.Address)==0);
  const auto* reflected=vm.FindType("half");assert(reflected&&reflected->Size==2&&reflected->Fields.Count==0);
  CppGenerator::Options options;options.EmitProgramMain=false;auto cpp=CppGenerator::Generate(module,source,options);if(!cpp.Success){puts(cpp.Error.CStr());return 7;}
  std::ofstream out(optimized?"Cache/ScalarStorage/Optimized.cpp":"Cache/ScalarStorage/Raw.cpp");out<<cpp.Source.CStr()<<R"CPP(
int main(){int result=99;VoidScriptRuntime::Half sum;VoidScriptGenerated::ScalarChecks_2EHalfSum(sum);if(sum.Bits!=0x4200)return 5;
VoidScriptGenerated::ScalarChecks_2ELocal(result);if(result)return 1;
VoidScriptGenerated::ScalarChecks_2EInstance(result);if(result)return 2;

VoidScriptGenerated::ScalarGraph graph;graph.Make();graph.Reset();
auto* data=VoidScriptRuntime::GraphObjectStorage::Get(graph.__Object);
return data->HalfValue==0&&data->IntegerValue==0?0:4;}
)CPP";
 }
 for(const char* bad:{"struct User {asm Write(in int& this){move r0,1;store r0,this;ret;}}","struct half { int field; }","struct half {asm Make(in int& this){move r0,0;store r0,this;ret;}}","struct Evil : const half {asm Make(){move r0,0.0h;store r0,this;ret;}}","library L {node F(){local {const int value=5;}int.Make(value);}}","library L {const_half value;}"}){
  Source input;input.Parshe(Text(bad));if(input.HasErrors())continue;auto composed=StandardLibrary::Compose(input,Text(read("Content/Standard/Standard.VoidScript").c_str()));auto module=NodeLowerer::LowerModule(composed,false);assert(!module.Success);
 }
 puts("SCALAR_STORAGE_PASS local/static/instance/graph writes, fixed layout, const rejection, old syntax rejection, raw and optimized");
}

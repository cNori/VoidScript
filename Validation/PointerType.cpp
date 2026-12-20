#include "Core/Graph/Lowering.h"
#include "Core/Graph/CppGenerator.h"
#include "Core/Runtime/ModuleInstance.h"
#include <stdio.h>
#include <string.h>
using Text=AssemblyProgram::Text;
int main()
{
 TypeInfo type;if(!TypeInfo::TryBuiltin("pointer",type)||type.Type!=TypeInfo::Kind::Pointer)return 1;
 Source source;source.Parshe(Text(R"VS(
library PointerChecks {
 asm Memory(out int result) {
  move r0,null;
  new r0,int[4];
  fill r0,int[4],7;
  load r1,result.Data;
  copy r0,int[0..1],r1,int[0..1];
  free r0;
  ret;
 }
 asm RoundTrip(in pointer address,out pointer value) pure {
  load r0,address;
  store r0,value;
  ret;
 }
}
)VS"));if(source.HasErrors())return 1;
 for(int optimized=0;optimized<2;++optimized)
 {
  auto module=NodeLowerer::LowerModule(source,optimized!=0);if(!module.Success){fprintf(stderr,"LOWER: %s\n",module.Error.CStr());return 1;}
  VoidScriptRuntime::ModuleInstance vm;if(!vm.Bind(module,source)){fprintf(stderr,"BIND: %s\n",vm.Error().CStr());return 1;}
  int result=0;void* output[]={&result};if(vm.Invoke("PointerChecks","Memory",output,1)!=VoidScriptRuntime::ExecutionState::Completed||result!=0x07070707){fprintf(stderr,"VM memory: %d %s\n",result,vm.Error().CStr());return 1;}
  int sentinel=42;void* address=&sentinel;void* value=nullptr;void* args[]={&address,&value};
  if(vm.Invoke("PointerChecks","RoundTrip",args,2)!=VoidScriptRuntime::ExecutionState::Completed||value!=address){fprintf(stderr,"VM pointer roundtrip: %s\n",vm.Error().CStr());return 1;}
  const auto* reflected=vm.FindType("pointer");if(!reflected||reflected->Type!=VE_TypeInfo::Kind::Pointer||reflected->Size!=sizeof(void*)){fputs("FAIL reflected pointer layout\n",stderr);return 1;}
  CppGenerator::Options options;options.EmitProgramMain=false;options.FullyOptimize=optimized!=0;options.Roots.Add(Text("PointerChecks.Memory"));options.Roots.Add(Text("PointerChecks.RoundTrip"));
  auto cpp=CppGenerator::Generate(module,source,options);if(!cpp.Success){fprintf(stderr,"CPP: %s\n",cpp.Error.CStr());return 1;}
  Text driver=cpp.Source;driver.Append(R"CPP(
#include <type_traits>
using PointerSignature=void(*)(void*,void*&);
static_assert(std::is_same<decltype(&VoidScriptGenerated::PointerChecks_2ERoundTrip),PointerSignature>::value,"pointer must map to void*");
int main(){int result=0;VoidScriptGenerated::PointerChecks_2EMemory(result);if(result!=0x07070707)return 1;int sentinel=42;void* address=&sentinel;void* value=nullptr;VoidScriptGenerated::PointerChecks_2ERoundTrip(address,value);return value==address?0:1;}
)CPP");
  FILE* file=fopen(optimized?"Cache/PointerType/Optimized.cpp":"Cache/PointerType/Raw.cpp","wb");if(!file)return 2;fwrite(driver.CStr(),1,driver.Length(),file);fclose(file);
 }
 puts("POINTER_TYPE_PASS builtin, reflection, interpreter memory operations and pointer roundtrip in both modes");return 0;
}

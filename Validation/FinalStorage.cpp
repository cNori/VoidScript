#include "Core/Graph/Lowering.h"
#include "Core/StandardLibrary.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Core/ASM/Validator.h"
#include "Diagnostic.h"
#include <assert.h>
#include <fstream>
#include <string>
#include <stdio.h>
using Text=AssemblyProgram::Text;
Text standard(){std::ifstream f("Content/Standard/Standard.VoidScript");std::string s((std::istreambuf_iterator<char>(f)),{});return Text(s.c_str());}
int main(){
 for(int optimized=0;optimized<2;++optimized){
  Source input;input.Parshe(Text(R"VS(
struct Pair {int B;int C;}
asm FieldRef(in Pair& A,out int before,out int after){load r0,A.B;store r0,before;move r0,37;store r0,A.C;load r0,A.C;store r0,after;ret;}
asm FieldCopy(in Pair A,out int before,out int after){load r0,A.B;store r0,before;move r0,37;store r0,A.C;load r0,A.C;store r0,after;ret;}
graph HalfStorage {half Value=1.0h;node Make(){}node Copy(in const HalfStorage& source){}node Destroy(){}node Reset(){Value.Make();}}
library LocalStorage {int[3] Values=[1,2,3];node Read(out int result){int.Assign(result,Values[1]);}node Run(out half result){local{half value=1.0h;}half.Make(value);half.Assign(result,value);}}
)VS"));assert(!input.HasErrors());auto source=StandardLibrary::Compose(input,standard());
  auto module=NodeLowerer::LowerModule(source,optimized!=0);if(!module.Success){puts(module.Error.CStr());return 1;}
  for(const auto& f:module.Functions)assert(AssemblyValidator::ValidateFinalStorage(f).Success);
  const auto assembly=module.Generate();assert(!assembly.IsEmpty()&&!strstr(assembly.CStr(),"__vs_slot"));
  for(const auto& function:module.Functions)
   if(function.Owner.Equals(Text("LocalStorage"))&&function.Name.Equals(Text("Run"))){
    // Reparse only the emitted VASM function: no standard library, high-level
    // declaration tree, original slot descriptors or generated C++ backend.
    Source raw;raw.Parshe(function.GenerateStructured(false));assert(!raw.HasErrors());
    auto lowered=NodeLowerer::LowerModule(raw,false);if(!lowered.Success){puts(lowered.Error.CStr());return 4;}
    VoidScriptRuntime::ModuleInstance direct;assert(direct.Bind(lowered,raw));
    const auto& entry=lowered.Functions[0];unsigned short value=0xffff;void* output[]={&value};
    assert(direct.Invoke(entry.Owner.CStr(),entry.Name.CStr(),output,1)==VoidScriptRuntime::ExecutionState::Completed&&value==0);
   }
  VoidScriptRuntime::ModuleInstance vm;if(!vm.Bind(module,source)){puts(vm.Error().CStr());return 3;}unsigned short result=0xffff;void* args[]={&result};
  assert(vm.Invoke("LocalStorage","Run",args,1)==VoidScriptRuntime::ExecutionState::Completed&&result==0);
  int read=0;void* readArgs[]={&read};assert(vm.Invoke("LocalStorage","Read",readArgs,1)==VoidScriptRuntime::ExecutionState::Completed&&read==2);
  struct PairData{int B,C;};
  for(const char* method:{"FieldRef","FieldCopy"}){
   PairData record{11,22};int before=0,after=0;void* fields[]={&record,&before,&after};
   assert(vm.Invoke("",method,fields,3)==VoidScriptRuntime::ExecutionState::Completed);
   assert(before==11&&after==37&&record.B==11&&record.C==(!strcmp(method,"FieldRef")?37:22));
  }
  assert(vm.CreateRoot("HalfStorage"));assert(vm.InvokeObject(*vm.Root(),"Reset")==VoidScriptRuntime::ExecutionState::Completed);
  auto field=vm.Member(vm.Root()->Identity(),"Value");assert(field.Address&&field.Size==2&&*static_cast<unsigned short*>(field.Address)==0);
  std::ofstream(optimized?"Cache/ScalarStorage/FinalStorage.Optimized.VoidAssembly":"Cache/ScalarStorage/FinalStorage.Raw.VoidAssembly")<<assembly.CStr();
 }
 for(const char* code:{
  "struct Holder{int Value;}library L{node Read(out int result){local{Holder h;}int.Assign(result,h.Value);}}",
  "library L{node Leak(out pointer address){local{int value=1;}Pointer.Assign(address,value.Data);}}"
 }){Source input;input.Parshe(Text(code));assert(!input.HasErrors());auto source=StandardLibrary::Compose(input,standard());auto module=NodeLowerer::LowerModule(source,false);if(module.Success||!strstr(module.Error.CStr(),"Local storage has not been lowered")){printf("EXPECTED STORAGE ERROR: %s\n",module.Error.CStr());return 2;}assert(module.Position.Line&&module.Position.Declaration);}
 AssemblyProgram invalid;invalid.Name=Text("PhantomLocal");AssemblyProgram::Slot slot;slot.Name=Text("__vs_slot2");slot.SourceName=Text("value");slot.Type=TypeInfo::FromName("half");invalid.Slots.Add(slot);
 for(const char* line:{"move r0,0.0h;","store r0,__vs_slot2;","ret;"}){AssemblyInstruction op;Text text(line);assert(op.TryParshe(text));invalid.Code.Add(op);invalid.Origins.Add({});}
 auto bad=AssemblyValidator::ValidateFinalStorage(invalid);assert(!bad.Success&&bad.Failure.Instruction==1&&bad.Failure.Operand==1);
 VoidScriptRuntime::Interpreter machine;VoidScriptRuntime::ExecutionDiagnostic diagnostic;assert(!machine.Bind(invalid,{},nullptr,diagnostic));
 assert(diagnostic.Error==VoidScriptRuntime::ExecutionError::InvalidOperand);assert(invalid.GenerateStructured(false).IsEmpty());
 AssemblyProgram noMetadata=invalid;noMetadata.Slots.Clear();assert(!AssemblyValidator::ValidateFinalStorage(noMetadata).Success);
 AssemblyProgram indexed=invalid;indexed.Code[1].Paramiters[1].ParamiterText=Text("Values[__vs_slot2]");assert(!AssemblyValidator::ValidateFinalStorage(indexed).Success);
 NodeLowerer::Module invalidModule;invalidModule.Success=true;invalidModule.Functions.Add(invalid);assert(invalidModule.Generate().IsEmpty());
 puts("FINAL_STORAGE_PASS raw/optimized VASM; instruction interpreter local+graph writes; phantom locals rejected before execution/export; explicit-memory diagnostics");
}

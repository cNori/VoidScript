#include "Core/Graph/Lowering.h"
#include "Core/Graph/Lookup.h"
#include "Core/Graph/CppGenerator.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Core/Runtime/NativeBindings.h"
#include "Core/StandardLibrary.h"
#include "Diagnostic.h"
#include "CallableFixture.h"
#include <fstream>
#include <string>
#include <stdio.h>
#include <assert.h>
using Text=AssemblyProgram::Text;
extern "C" const VE_Reflect::Module* VE_Reflect_Get_CallableFixture();
int (*GlobalCallback)(int)=BindingFree;
const int BindingFixture::Answer=42;
int AddressValue=37; int* BindingFixture::Address=&AddressValue;
NativeLockedValue BindingFixture::Global;
const NativeLockedValue BindingFixture::ReadonlyGlobal;
const NativeFieldValue BindingFixture::Snapshot;
const BindingFixture BindingFixture::Preset{};
std::string read(const char* path){std::ifstream f(path);return std::string((std::istreambuf_iterator<char>(f)),{});}
const VE_Reflect::Function* resolve(void* ctx,const AssemblyProgram::Callee& callee,Text& error){auto& b=*static_cast<VoidScriptRuntime::NativeBindings*>(ctx);VoidScriptRuntime::NativeBindingDiagnostic d;auto* f=b.Resolve(callee,d);if(!f){error=b.Describe(d);for(size_t n=0;n<callee.Declaration->Pins.Count();++n){const auto* p=callee.Declaration->GetPin(n);printf("PIN %s type=%s kind=%d native=%llu size=%llu const=%d ref=%d out=%d\n",p->Name.CStr(),p->DeclaredType.Name.CStr(),int(p->DeclaredType.Type),(unsigned long long)p->DeclaredType.NativeSymbol,(unsigned long long)p->DeclaredType.NativeSize,p->IsConst,p->IsReference,p->Flow==VariableDeclaration::Direction::Out);}}return f;}
int main()
{
 setvbuf(stdout,nullptr,_IONBF,0);
 // Implemented accessors must not use interface-only signatures or empty bodies.
 for(const char* invalid:{"struct EmptyGetter {int X {get;}}", "struct EmptyGetter {int X {get {}}}",
     "struct EmptyGetter {int X {get {/*comment*/;}}}",
     "struct EmptyGetter {int X {[External(\"C++\",\"EmptyGetter::X\")]get;}}",
     "struct EmptySetter {int X {set;}}"})
 {
  Source bad;Diagnostic::Clear();bad.Parshe(Text(invalid));assert(bad.HasErrors());
 }
 {Source signatures;signatures.Parshe(Text("interface GetterContract {int X {get;set;}}"));assert(!signatures.HasErrors());}
 for(const char* invalid:{
  "library OnlyStatic {} library Check {node Unused(in OnlyStatic item){}}",
  "library OnlyStatic {} library Check {node Unused(out OnlyStatic item){}}",
  "library OnlyStatic {} library Check {node Unused(in const OnlyStatic& item){}}",
  "library OnlyStatic {} struct Check {OnlyStatic[2] items;}",
  "library OnlyStatic {} library Check {node Unused(){local {OnlyStatic item;}}}",
  "library OnlyStatic {} blueprint Alias : OnlyStatic {} library Check {node Unused(in Alias item){}}"})
 {
  Source bad;bad.Parshe(Text(invalid));assert(!bad.HasErrors());
  auto module=NodeLowerer::LowerModule(bad,false);
  assert(!module.Success && strstr(module.Error.CStr(),"static scope") && strstr(module.Error.CStr(),"OnlyStatic"));
 }
 {
  Source bad;bad.Parshe(Text("library OnlyStatic {} library Check {node Take(in int item){} node Bad(){Take(OnlyStatic);}}"));
  auto module=NodeLowerer::LowerModule(bad,false);assert(!module.Success);
 }
 for(const char* path:{"Source/VoidScript/Host/Generated/FlaxRender2D.VoidScript","Source/VoidScript/Core/Runtime/Generated/RuntimeReflection.VoidScript"})
 {
  Source generated;generated.Parshe(Text(read(path).c_str()));
  if(generated.HasErrors()){for(size_t n=0;n<Diagnostic::Count();++n)puts(Diagnostic::Get(n).CStr());return 10;}
 }
 const auto& native=*VE_Reflect_Get_CallableFixture();
 struct Derived:VirtualFixture{int Value(int value)override{return value+40;}} object;
 bool staticBorrow=false;
 for(const auto& function:native.Functions)
  if(!strcmp(function.QualifiedName,"BindingFixture::Global")){
   void* address=nullptr;function.Invoke(nullptr,nullptr,&address);
   assert(address==&BindingFixture::Global);staticBorrow=true;
  }
 assert(staticBorrow);
 bool virtualCall=false,pointerCall=false;
 for(const auto& f:native.Functions)
 {
   int input=2,result=0;void* args[]={&input};
   if(!strcmp(f.QualifiedName,"VirtualFixture::Value")){f.Invoke(&object,args,&result);assert(result==42);virtualCall=true;}
   if(!strcmp(f.QualifiedName,"BindingFixture::Callback")){BindingFixture fixture;fixture.Callback=BindingFree;f.Invoke(&fixture,args,&result);assert(result==3);fixture.Callback=[](int x){return x+10;};f.Invoke(&fixture,args,&result);assert(result==12);pointerCall=true;}
 }
 assert(virtualCall&&pointerCall);
 auto text=read("Cache/VE_Reflect/CallableTests/CallableFixture.VoidScript");
 assert(text.find("library BindingFixture")==std::string::npos);
 auto bindingBegin=text.find("struct BindingFixture"), bindingEnd=text.find("struct VirtualFixture");
 assert(bindingBegin!=std::string::npos && text.find("node Make(",bindingBegin)<bindingEnd);
 assert(text.find("node BindingFree(")!=std::string::npos);
 assert(text.find("event Value(")!=std::string::npos);
 assert(text.find("event Callback(")!=std::string::npos);
 assert(text.find("event GlobalCallback(")!=std::string::npos);
 assert(text.find("int Width\n")!=std::string::npos);
 assert(text.find("blueprint BindingAlias : BindingFixture")!=std::string::npos);
 assert(text.find("blueprint ActiveReal : float")!=std::string::npos);
 assert(text.find("int Answer\n")!=std::string::npos);
 assert(text.find("node SetOnly(")!=std::string::npos && text.find("node SetMismatch(")!=std::string::npos);
 text+=read("Validation/StructFunctions.VoidScript");
 text+=R"VS(
library BindingChecks
{
 node Fields(in BindingFieldFixture& item,out int value)
 {
   node readonly=BindingFixture.GetReadonlyGlobal();
   int.Assign(value,readonly.value.Number);
   node shared=BindingFixture.GetGlobal();
   int.Assign(shared.value.Number,12);
   node snapshot=BindingFixture.GetSnapshot();
   int.Assign(item.Payload.Number,19);
   node copied=NativeFieldValue.Make(item.Payload);
   int.Assign(copied.value.Number,23);
   int.Assign(item.Samples[1],5);
   int.Assign(value,int.Add(item.Payload.Number,copied.value.Number));
 }
 asm PointerCheck(out pointer value) {call BindingFixture.GetAddress,value;ret;}
 node Run(in BindingAlias& item,out int value)
 {
   item.Width.set(11);
   node width=item.Width.get();
   node added=item.Add(2);
   int.Assign(value,int.Add(width,added));
 }
 node Factory(out int result)
 {
   node created = BindingAlias.Make();
   node width = created.value.Width.get();
   int.Assign(result,width);
 }
 node Constants(out int result)
 {
   node answer=BindingAlias.Answer.get();
   node preset=BindingAlias.Preset.get();
   int.Assign(result,int.Add(answer,preset.value.Stored));
 }
 node Pointers(in BindingFixture& item,out int value)
 {
   node a=item.Callback(2);
   node b=GlobalCallback(3);
   int.Assign(value,int.Add(a,b));
 }
}
)VS";
 puts("PARSING"); Source parsed;parsed.Parshe(Text(text.c_str()));
 if(parsed.HasErrors()){for(size_t n=0;n<Diagnostic::Count();++n)puts(Diagnostic::Get(n).CStr());return 2;}
 puts("COMPOSING"); auto source=StandardLibrary::Compose(parsed,Text(read("Content/Standard/Standard.VoidScript").c_str()));
 VoidScriptRuntime::NativeBindings bindings;bindings.AddModule(native);
 puts("PROJECTING"); Text error;if(!bindings.Project(source,error)){puts(error.CStr());return 3;}
 {
  auto alias=FunctionLookup(source).ResolveType(TypeInfo::FromName("BindingAlias"));
  auto original=FunctionLookup(source).ResolveType(TypeInfo::FromName("BindingFixture"));
  assert(alias.SymbolId==original.SymbolId && alias.NativeSymbol==original.NativeSymbol && alias.NativeSize==original.NativeSize);
  Source cycle;cycle.Parshe(Text("blueprint A : B {} blueprint B : A {}"));
  assert(FunctionLookup(cycle).ResolveType(TypeInfo::FromName("A")).Type==TypeInfo::Kind::Unresolved);
 }
 {
  Source readonlySource;
  std::string readonlyText=read("Cache/VE_Reflect/CallableTests/CallableFixture.VoidScript")+
   "library ReadonlyCheck {node Bad(){node value=BindingFixture.GetReadonlyGlobal();int.Assign(value.value.Number,9);}}";
  readonlySource.Parshe(Text(readonlyText.c_str()));
  assert(!readonlySource.HasErrors());
  auto readonlyModule=StandardLibrary::Compose(readonlySource,Text(read("Content/Standard/Standard.VoidScript").c_str()));
  assert(bindings.Project(readonlyModule,error));
  assert(!NodeLowerer::LowerModule(readonlyModule,false).Success);
 }
 for(int optimized=0;optimized<2;++optimized)
 {
  puts("LOWERING"); auto module=NodeLowerer::LowerModule(source,optimized!=0);
  if(!module.Success){puts(module.Error.CStr());return 4;}
  puts("BINDING"); VoidScriptRuntime::ModuleInstance vm;if(!vm.Bind(module,source,resolve,&bindings)){puts(vm.Error().CStr());return 5;}
  puts("EXECUTING"); BindingFixture item;item.Callback=BindingFree;int result=0;void* args[]={&item,&result};
  if(vm.Invoke("BindingChecks","Run",args,2)!=VoidScriptRuntime::ExecutionState::Completed||result!=24||item.Stored!=11){printf("VM Run %d %d %s\n",result,item.Stored,vm.Error().CStr());return 6;}
  if(vm.Invoke("BindingChecks","Pointers",args,2)!=VoidScriptRuntime::ExecutionState::Completed||result!=7){printf("VM Pointers %d %s\n",result,vm.Error().CStr());return 7;}
  BindingFieldFixture fields; void* fieldArgs[]={&fields,&result};
  int liveBefore = NativeFieldValue::Live();
  if(vm.Invoke("BindingChecks","Fields",fieldArgs,2)!=VoidScriptRuntime::ExecutionState::Completed||result!=42||fields.Payload.Number!=19||fields.Samples[1]!=5||BindingFixture::Global.Number!=12){printf("VM fields %d %s\n",result,vm.Error().CStr());return 13;}
  if(NativeFieldValue::Live()!=liveBefore){puts("Native field copy lifetime mismatch");return 14;}
  void* address=nullptr;void* pointerArgs[]={&address};
  assert(vm.Invoke("BindingChecks","PointerCheck",pointerArgs,1)==VoidScriptRuntime::ExecutionState::Completed&&address==BindingFixture::Address);
  void* plainArgs[]={&result};
  if(vm.Invoke("StructFunctionCases","Run",plainArgs,1)!=VoidScriptRuntime::ExecutionState::Completed||result!=22){printf("VM struct %d %s\n",result,vm.Error().CStr());return 9;}
  if(vm.Invoke("BindingChecks","Constants",plainArgs,1)!=VoidScriptRuntime::ExecutionState::Completed||result!=45){printf("VM constants %d %s\n",result,vm.Error().CStr());return 11;}
  if(vm.Invoke("BindingChecks","Factory",plainArgs,1)!=VoidScriptRuntime::ExecutionState::Completed||result!=3){printf("VM factory %d %s\n",result,vm.Error().CStr());return 12;}
  CppGenerator::Options options;options.Native=resolve;options.Context=&bindings;options.EmitProgramMain=false;
  auto cpp=CppGenerator::Generate(module,source,options);if(!cpp.Success){puts(cpp.Error.CStr());return 8;}
  std::ofstream out(optimized?"Cache/VE_Reflect/CallableTests/Optimized.cpp":"Cache/VE_Reflect/CallableTests/Raw.cpp");out<<cpp.Source.CStr()<<R"CPP(
int (*GlobalCallback)(int)=BindingFree;
const int BindingFixture::Answer=42;
int AddressValue=37; int* BindingFixture::Address=&AddressValue;
NativeLockedValue BindingFixture::Global;
const NativeLockedValue BindingFixture::ReadonlyGlobal;
const NativeFieldValue BindingFixture::Snapshot;
const BindingFixture BindingFixture::Preset{};
int main(){BindingFixture item;item.Callback=BindingFree;int result=0;
VoidScriptGenerated::BindingChecks_2ERun(item,result);if(result!=24||item.Stored!=11)return 1;
VoidScriptGenerated::BindingChecks_2EPointers(item,result);if(result!=7)return 2;
VoidScriptGenerated::StructFunctionCases_2ERun(result);if(result!=22)return 3;
VoidScriptGenerated::BindingChecks_2EConstants(result);if(result!=45)return 4;
VoidScriptGenerated::BindingChecks_2EFactory(result);if(result!=3)return 5;
BindingFieldFixture lifetime; void* address=nullptr;VoidScriptGenerated::BindingChecks_2EPointerCheck(address);if(address!=BindingFixture::Address)return 7;
int liveBefore=NativeFieldValue::Live();
BindingFieldFixture fields; VoidScriptGenerated::BindingChecks_2EFields(fields,result);
if(result!=42||fields.Payload.Number!=19||fields.Samples[1]!=5||BindingFixture::Global.Number!=12||NativeFieldValue::Live()!=liveBefore+1)return 6;
return 0;}
)CPP";
 }
 puts("CALLABLE_PROJECTION_PASS ordinary nodes, virtual/pointer events, getter/setter properties, raw/optimized VM and C++ generation");
}

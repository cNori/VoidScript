#include "Core/Graph/Lowering.h"
#include "Core/Graph/CppGenerator.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Core/Runtime/NativeBindings.h"
#include "Core/StandardLibrary.h"
#include "Diagnostic.h"
#include "Callback.h"
#include "DelegateFixture.h"
#include <fstream>
#include <string>
#include <assert.h>
#include <stdio.h>
using Text=AssemblyProgram::Text;
extern "C" const VE_Reflect::Module* VE_Reflect_Get_DelegateFixture();
std::string read(const char* path){std::ifstream f(path);return std::string((std::istreambuf_iterator<char>(f)),{});}
const VE_Reflect::Function* resolve(void* ctx,const AssemblyProgram::Callee& callee,Text& error){VoidScriptRuntime::NativeBindingDiagnostic d;auto& b=*static_cast<VoidScriptRuntime::NativeBindings*>(ctx);auto* f=b.Resolve(callee,d);if(!f)error=b.Describe(d);return f;}
int main(){
 setvbuf(stdout,nullptr,_IONBF,0);
 auto text=read("Cache/VE_Reflect/DelegateTests/DelegateFixture.VoidScript");
 for(const char* name:{"Shown","Hidden","Resized","MouseMove","KeyDown","MouseDown","MouseWheel","TouchDown","DragDrop","HitTest","LeftButtonHit","Closing","Update"})
  assert(text.find(std::string("event ")+name+"(")!=std::string::npos);
 text+=R"VS(
library DelegateChecks
{
 float LastX;
 node OnResize(in DelegatePoint point){float.Assign(LastX,point.X);}
 node OnMove(in const DelegatePoint& point){float.Assign(LastX,point.Y);}
 node Read(out float x){float.Assign(x,LastX);}
 node OnShown(){}
 node OnClose(in DelegateClose reason,in bool& cancel){bool.Assign(cancel,true);}
 asm OnDrag(in pointer payload,in const DelegatePoint& position,in DelegateKey& effect){move r0,2;store r0,effect;ret;}
 asm OnHit(in const DelegatePoint& position,in DelegateKey& code,in bool& handled){move r0,2;store r0,code;move r0,true;store r0,handled;ret;}
 node Bind(in DelegateFixture& item){item.BindResized(OnResize);item.BindMouseMove(OnMove);item.BindShown(OnShown);item.BindClosing(OnClose);item.BindDragDrop(OnDrag);item.BindHitTest(OnHit);}
 node Fire(in DelegateFixture& item,in pointer payload,in const DelegatePoint& point,in DelegateKey& code,in bool& flag){item.DragDrop(payload,point,code);item.HitTest(point,code,flag);item.Closing(DelegateClose.User,flag);}
}
)VS";
 Source parsed;parsed.Parshe(Text(text.c_str()));
 if(parsed.HasErrors()){for(size_t n=0;n<Diagnostic::Count();++n)puts(Diagnostic::Get(n).CStr());return 2;}
 auto source=StandardLibrary::Compose(parsed,Text(read("Content/Standard/Standard.VoidScript").c_str()));
 VoidScriptRuntime::NativeBindings bindings;bindings.AddModule(*VE_Reflect_Get_DelegateFixture());Text error;
 if(!bindings.Project(source,error)){puts(error.CStr());return 3;}
  for(const auto& bad: {std::make_pair("in int code","BindKeyDown"),std::make_pair("in DelegateClose reason,in bool cancel","BindClosing"),std::make_pair("in DelegatePoint& point","BindMouseMove")}){
  Source invalid;std::string code=read("Cache/VE_Reflect/DelegateTests/DelegateFixture.VoidScript")+"library Bad {node Target("+bad.first+"){} node Bind(in DelegateFixture& item){item."+bad.second+"(Target);}}";
  invalid.Parshe(Text(code.c_str()));auto composed=StandardLibrary::Compose(invalid,Text(read("Content/Standard/Standard.VoidScript").c_str()));
  assert(bindings.Project(composed,error));auto lowered=NodeLowerer::LowerModule(composed,false);
  assert(!lowered.Success&&strstr(lowered.Error.CStr(),"callback signature mismatch"));
 }
 for(int optimized=0;optimized<2;++optimized){
  auto module=NodeLowerer::LowerModule(source,optimized!=0);if(!module.Success){puts(module.Error.CStr());return 4;}
  DelegateFixture item;DelegatePoint point{3,4};DelegatePayload payload{9};
  {
   VoidScriptRuntime::ModuleInstance vm;if(!vm.Bind(module,source,resolve,&bindings)){puts(vm.Error().CStr());return 5;}
   void* bindArgs[]={&item};if(vm.Invoke("DelegateChecks","Bind",bindArgs,1)!=VoidScriptRuntime::ExecutionState::Completed){puts(vm.Error().CStr());return 6;}
      float x=0;void* readArgs[]={&x};item.Resized(point);assert(vm.Invoke("DelegateChecks","Read",readArgs,1)==VoidScriptRuntime::ExecutionState::Completed&&x==3);
   item.MouseMove(point);assert(vm.Invoke("DelegateChecks","Read",readArgs,1)==VoidScriptRuntime::ExecutionState::Completed&&x==4);
   bool flag=false;item.Closing(DelegateClose::User,flag);assert(flag);
   DelegateKey code=DelegateKey::One;item.DragDrop(&payload,point,code);assert(code==DelegateKey::Two);
   flag=false;code=DelegateKey::One;item.HitTest(point,code,flag);assert(flag&&code==DelegateKey::Two);
   flag=false;code=DelegateKey::One;void* pointer=&payload;void* args[]={&item,&pointer,&point,&code,&flag};
   if(vm.Invoke("DelegateChecks","Fire",args,5)!=VoidScriptRuntime::ExecutionState::Completed){puts(vm.Error().CStr());return 7;}
   assert(flag&&code==DelegateKey::Two);
  }
  bool flag=false;item.Closing(DelegateClose::User,flag);assert(!flag); // revoked after VM teardown
  CppGenerator::Options options;options.Native=resolve;options.Context=&bindings;options.EmitProgramMain=false;
  auto cpp=CppGenerator::Generate(module,source,options);if(!cpp.Success){puts(cpp.Error.CStr());return 8;}
  std::ofstream out(optimized?"Cache/VE_Reflect/DelegateTests/Optimized.cpp":"Cache/VE_Reflect/DelegateTests/Raw.cpp");out<<cpp.Source.CStr()<<R"CPP(
int main(){DelegateFixture item;VoidScriptGenerated::DelegateChecks_2EBind(item);
bool flag=false;item.Closing(DelegateClose::User,flag);if(!flag)return 1;
DelegatePoint point{3,4};DelegatePayload payload{9};DelegateKey code=DelegateKey::One;
float x=0;item.Resized(point);VoidScriptGenerated::DelegateChecks_2ERead(x);if(x!=3)return 3;
item.MouseMove(point);VoidScriptGenerated::DelegateChecks_2ERead(x);if(x!=4)return 4;
flag=false;VoidScriptGenerated::DelegateChecks_2EFire(item,&payload,point,code,flag);
return flag&&code==DelegateKey::Two?0:2;}
)CPP";
 }
 puts("DELEGATE_VM_PASS signatures, pointer/ref callbacks, mutable enum/bool, revocation, raw and optimized");
}



#include "Core/Graph/CppGenerator.h"
#include <assert.h>
#include <fstream>
#include <stdio.h>
using Text = AssemblyProgram::Text;
int main()
{
    Source source;
    source.Parshe(Text(R"VS(
 library State { int Makes=0; }
 graph Counter {
  int Value=0;
  asm Make(){load r0,State.Makes;add r0,r0,1;store r0,State.Makes;ret;}
  node Copy(in const Counter& source){}
  node Destroy(){}
  asm Tick(in float seconds){load r0,this.Value;add r0,r0,1;store r0,this.Value;ret;}
  asm Read(out int value){load r0,this.Value;store r0,value;ret;}
 }
 library Entry {
  Counter Game;
  asm main(out int errorcode){call Counter.Make,Game;move r0,0;store r0,errorcode;ret;}
  asm Tick(in float deltaTime){call Counter.Tick,Game,deltaTime;ret;}
  asm Read(out int value){call Counter.Read,Game,value;ret;}
  asm Destroy(){call Counter.Destroy,Game;ret;}
 }
 )VS"));
    assert(!source.HasErrors());
    auto module = NodeLowerer::LowerModule(source, true);
    if (!module.Success)
    {
        puts(module.Error.CStr());
        return 1;
    }
    CppGenerator::Options options;
    options.FinalCompile = true;
    options.EmitCookedModule = true;
    options.EmitProgramMain = false;
    auto generated = CppGenerator::Generate(module, source, options);
    if (!generated.Success)
    {
        puts(generated.Error.CStr());
        return 2;
    }
    assert(!strstr(generated.Source.CStr(), "VE_GetNativeModule_v2"));
    std::ofstream output("Cache/Cooked/Program.cpp");
    output << generated.Source.CStr() << R"CPP(
#include <assert.h>
#include <stdio.h>
using namespace VoidScriptRuntime;
int main(){
 size_t count=0;auto* programs=GetCookedPrograms(count);const CookedProgram* graph=nullptr;const CookedProgram* entry=nullptr;
 for(size_t n=0;n<count;++n){if(!strcmp(programs[n].Owner,"Counter"))graph=programs+n;if(!strcmp(programs[n].Owner,"Entry"))entry=programs+n;}
 assert(graph&&entry);auto* a=graph->Module->Create();auto* b=graph->Module->Create();assert(a&&b&&a!=b);
 auto invoke=[](const CookedProgram* p,void* context,const char* name,void* arg=nullptr){void* args[]={arg};assert(p->Module->CanInvoke(p->Owner,name,arg?1:0));assert(p->Module->Invoke(context,p->Owner,name,arg?args:nullptr,arg?1:0));};
 invoke(graph,a,"Make");invoke(graph,b,"Make");float dt=0.1f;invoke(graph,a,"Tick",&dt);invoke(graph,a,"Tick",&dt);
 int x=0,y=0;invoke(graph,a,"Read",&x);invoke(graph,b,"Read",&y);assert(x==2&&y==0);
 graph->Module->Release(a);graph->Module->Release(b);
 auto* game=entry->Module->Create();int status=-1;invoke(entry,game,"main",&status);assert(status==0);invoke(entry,game,"Tick",&dt);invoke(entry,game,"Read",&x);assert(x==1);invoke(entry,game,"Destroy");entry->Module->Release(game);
 puts("COOKED_PASS linked registry; separate graph states; lifecycle and library callbacks; no compiler/JIT library linked");
}
)CPP";
    puts("COOKED_CPP_GENERATED");
}

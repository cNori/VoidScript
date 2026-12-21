#include "Core/Graph/Lowering.h"
#include "Core/StandardLibrary.h"
#include "Core/Graph/CppGenerator.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Diagnostic.h"
#include <stdio.h>
#include <string.h>
using Text=AssemblyProgram::Text;
int main()
{
    FILE* file=fopen("Content/Standard/Standard.VoidScript","rb");if(!file)return 2;
    Text text;char bytes[4096];size_t n;while((n=fread(bytes,1,sizeof(bytes),file)))text.Append(bytes,n);fclose(file);
    Source standard;standard.Parshe(text);if(standard.HasErrors())return 2;
    struct Test{const char* Name;const char* Code;const char* Error;};
    const Test tests[]={
        {"sibling scoped aliases", "library L {node P(in int v,out int value){int.Assign(value,v);}node N(out int result){node seq=Sequence(execute){then 0:{node cell=P(11);int.Assign(result,cell.value);}then 1:{node cell=P(22);int.Assign(result,cell.value);}}}}", nullptr},
        {"sibling pure aliases", "library L {node N(out int result){node seq=Sequence(execute){then 0:{node cell=int.Add(1,2);int.Assign(result,cell.value);}then 1:{node cell=int.Add(4,5);int.Assign(result,cell.value);}}}}", nullptr},
        {"callback scoped goto", "library L {node P(out int value){int.Assign(value,7);}node N(out int result){Branch(execute,true){true:{goto cell.exec;node cell=P();int.Assign(result,cell.value);}false:{goto cell.exec;node cell=P();int.Assign(result,cell.value);}}}}", nullptr},
        {"overlapping instance aliases", "library L {node N(out int result){node cell=int.Add(1,2);Branch(execute,true){true:{node cell=int.Add(3,4);int.Assign(result,cell.value);}false:{}}}}", "Duplicate node instance name"},
        {"nested duplicate diagnostic", "library L {\nnode Outer(){Inner();}\nnode Inner(){\nnode cell=int.Make();\nnode cell=int.Make();\n}\n}", "Duplicate node instance name"},
        {"specialized exec fanout locations", "library L {macro Fork(in exec execute,out exec[Count] then){node a=Branch(execute,true){true:{}false:{}}node b=Branch(execute,false){true:{}false:{}}}node N(){Fork(execute){then 0:{}}}}", "more than one destination"},
        {"specialized macro diagnostic lifetime", "macro Broken(in exec exec, out exec[Count] then){node bad = Missing();} library L {node N(){Broken(execute){then 0:{}}}}", "Missing"},
        {"literal scalar terminates member lookup", "struct double {const_double self;} library L {asm N(in double A){load r0,A.self.self;ret;}}", "Unresolved operand symbol"},
        {"literal scalar field", "struct double {const_double self;} library L {asm N(in double A,out double result){load r0,A.self;store r0,result;ret;}}", nullptr},
        {"undeclared generated call alias", "library L {asm N(){call __vs_callee0,20,r0;ret;}}", "declared node or event"},
        {"branch sibling", "library L {node P(out int value){int.Assign(value,7);} node N(out int result){Branch(execute,true){true:{node p=P();} false:{int.Assign(result,p.value);}}}}","Unresolved operand symbol"},
        {"pure exec", "library L {node N(in exec exec,out exec then) pure {exec:{goto then;}}}","Pure nodes cannot"},
        {"half exec", "library L {node N(out exec then){goto then;}}","both input and output"},
        {"own output as exec source", "library L {node N(in exec exec,out exec then){exec:{Branch(then,true){true:{} false:{}}}}}","containing input or a node output"},
        {"exec as data", "library L {node N(out int result){node p=Branch(execute,true){true:{int.Assign(result,p.true);} false:{}}}}","value"},
        {"data as exec", "library L {node P(out int value){int.Assign(value,7);} node N(){node p=P();Branch(p.value,true){true:{} false:{}}}}","exec source"},
        {"goto data", "library L {node P(out int value){int.Assign(value,7);} node N(){node p=P();goto p.value;}}","Exec target"},
        {"output storage write", "library L {macro P(in exec exec,out int value,out exec then){exec:{int.Assign(value,7);goto then;}} node N(){node p=P(execute){then:{int.Assign(p.value,1);}}}}","overload"},
        {"join before producer", "library L {node P(out int value){int.Assign(value,7);} node Q(in int input,out int value){int.Assign(value,input);} node N(out int result){Branch(execute,true){true:{goto p.exec;}false:{goto q.exec;}} node p=P();node q=Q(p.value);int.Assign(result,q.value);}}","before execution"},
        {"local future output", "library L {macro P(in exec exec,out int value,out exec then){exec:{int.Assign(value,7);goto then;}} node N(){local{int x=p.value;}node p=P(execute){then:{}}}}","before execution"},
        {"macro caller leak", "library L {macro M(in exec exec,out exec then){exec:{int.Assign(magic,1);goto then;}} node N(){local{int magic=0;}M(execute){then:{}}}}","magic"},
        {"macro declared global", "library L {int Counter=0;macro M(in exec exec,out exec then){exec:{int.Assign(Counter,1);goto then;}} node N(){M(execute){then:{}}}}",nullptr},
        {"inactive branch output", "library L {node N(){node b=Branch(execute,true){true:{Branch(b.false,true){true:{}false:{}}} false:{}}}}","not active on this path"},
        {"exec fanout", "library L {node N(){node b=Branch(execute,true){true:{Branch(b.true,true){true:{}false:{}}} false:{Branch(b.true,false){true:{}false:{}}}}}}","more than one destination"},
        {"exec merge", "library L {node P(out int value){int.Assign(value,7);}node N(out int result){node b=Branch(execute,true){true:{goto p.exec;}false:{goto p.exec;}} node p=P();int.Assign(result,p.value);}}",nullptr},
        {"pure instance dependency", "graph G{node Make(){}node Copy(in const G& source){}node Destroy(){}asm Get(out int value) pure{move r0,7;store r0,value;ret;}}library L{G Object;node N(out int result){int.Assign(result,p.value);node p=Object.Get();}}",nullptr},
        {"ordinary output", "library L {node P(out int value){int.Assign(value,7);} node N(out int result){node p=P();int.Assign(result,p.value);}}",nullptr},
        {"future output", "library L {node P(out int value){int.Assign(value,7);} node N(out int result){int.Assign(result,p.value);node p=P();}}","before execution"},
        {"input read", "library L {node P(in int input,out int value){int.Assign(value,input);} node N(out int result){node p=P(7);int.Assign(result,p.input);}}","input pin"},
        {"unknown output", "library L {node P(out int value){int.Assign(value,7);} node N(out int result){node p=P();int.Assign(result,p.magic);}}","no declared output"},
        {"phantom then", "library L {node N(){Branch(ghost.then,true){true:{} false:{}}}}","exec source"},
        {"wrong exec direction", "library L {node N(){node b=Branch(execute,true){true:{Branch(b.execute,true){true:{} false:{}}} false:{}}}}","input pin"},
        {"goto output", "library L {node N(){node b=Branch(execute,true){true:{goto b.true;} false:{}}}}","Exec target"},
        {"bad callback", "library L {node N(){Branch(execute,true){magic:{}}}}","declared exec output"},
        {"callback on input", "library L {node N(){Branch(execute,true){execute:{}}}}","declared exec output"},
        {"duplicate callback", "library L {node N(){Branch(execute,true){true:{} true:{}}}}","Duplicate callback"},
        {"fixed array bounds", "library L {asm S(in exec exec,out exec[2] then){exec: jump then[0];ret;} node N(){S(execute){then[2]:{}}}}","out of bounds"},
        {"fixed array valid", "library L {asm S(in exec exec,out exec[2] then){exec: jump then[0];ret;} node N(){S(execute){then[1]:{}}}}",nullptr},
        {"scalar index", "library L {node N(){Branch(execute,true){true[0]:{}}}}","cannot be indexed"},
        {"negative index", "library L {node N(){Sequence(execute){then[-1]:{}}}}","index"},
        {"unknown root entry", "library L {node N(){unknown:{}}}","declared exec input"},
        {"duplicate root entry", "library L {node N(in exec exec,out exec then){exec:{} exec:{}}}","Duplicate exec"},
        {"output entry", "library L {node N(in exec exec,out exec then){then:{}}}","declared exec input"},
        {"explicit data", "library L {macro P(in exec exec,out int value,out exec then){exec:{int.Assign(value,7);goto then;}} node N(out int result){node p=P(execute){then:{int.Assign(result,p.value);}}}}",nullptr},
        {"explicit future data", "library L {macro P(in exec exec,out int value,out exec then){exec:{int.Assign(value,7);goto then;}} node N(out int result){int.Assign(result,p.value);node p=P(){then:{}}}}","before execution"},
        {"tail after branch", "library L {node N(out int result){Branch(execute,true){true:{} false:{}} int.Assign(result,1);}}","Unreachable"},
        {"return tail", "library L {node N(out int result){return;int.Assign(result,1);}}","Unreachable"},
        {"pure forward dependency", "library L {node N(out int result){int.Assign(result,p.value);node p=int.Add(2,3);}}",nullptr},
        {"pure dependency effect", "library L {node P(out int value){int.Assign(value,7);} node N(out int result){node sum=int.Add(p.value,1);int.Assign(result,sum.value);node p=P();}}","before execution"},
        {"pure cycle", "library L {node N(out int result){node a=int.Add(b.value,1);node b=int.Add(a.value,1);int.Assign(result,a.value);}}","Cyclic pure"},
        {"named function exec", "library L {node P(out int value){int.Assign(value,7);} node N(out int result){goto p.exec;node p=P();int.Assign(result,p.value);}}",nullptr}
    };
    for(int optimized=0;optimized<2;++optimized)for(const auto& test:tests)
    {
        Diagnostic::Clear();Source parsed;parsed.Parshe(Text(test.Code));if(parsed.HasErrors()){fprintf(stderr,"PARSE %s\n",test.Name);for(size_t n=0;n<Diagnostic::Count();++n)puts(Diagnostic::Get(n).CStr());return 1;}
        auto source=StandardLibrary::Compose(parsed,standard);auto module=NodeLowerer::LowerModule(source,optimized!=0);
        if(strcmp(test.Name,"specialized macro diagnostic lifetime")==0)
        {
            if(!module.Position.Declaration||!module.Position.GeneratedOwners.Count())
            {fprintf(stderr,"FAIL macro diagnostic lost generated declaration ownership\n");return 1;}
            Source pressure[64];
            for(size_t n=0;n<64;++n)pressure[n].Parshe(Text("node Replacement(){}"));
            if(!module.Position.Declaration->Name.Equals(Text("Broken")))
            {fprintf(stderr,"FAIL macro diagnostic points to a replaced declaration\n");return 1;}
        }
        if(strcmp(test.Name,"exec fanout")==0||strcmp(test.Name,"specialized exec fanout locations")==0)
        {
            if(!module.Position.Line||!module.Position.Column||!module.Position.Related.Count())
            {fprintf(stderr,"FAIL exec fanout lost primary/related coordinates\n");return 1;}
            const auto& first=module.Position.Related[0];
            if(!first.Line||!first.Column||!strstr(module.Error.CStr(),"Branch"))
            {fprintf(stderr,"FAIL exec fanout lacks readable call names/first connection\n");return 1;}
            if(strcmp(test.Name,"specialized exec fanout locations")==0&&
                (!module.Position.SourceDeclaration||module.Position.SourceDeclaration==module.Position.Declaration||module.Position.Related.Count()!=2))
            {fprintf(stderr,"FAIL specialized exec fanout lost original macro or expansion call\n");return 1;}
        }
        if(strcmp(test.Name,"nested duplicate diagnostic")==0)
        {
            if(strstr(module.Error.CStr(),"Cannot lower node body")||!strstr(module.Error.CStr(),"L.Inner:")||
                !module.Position.Declaration||!module.Position.Declaration->Name.Equals(Text("Inner"))||module.Position.Related.Count()<2)
            {fprintf(stderr,"FAIL nested error does not identify its actual declaration and call chain: %s\n",module.Error.CStr());return 1;}
            const auto& previous=module.Position.Related[0];
            if(!previous.Line||!previous.Column||previous.Line>=module.Position.Line||!strstr(previous.Message.CStr(),"First declaration"))
            {fprintf(stderr,"FAIL duplicate error lost previous declaration location\n");return 1;}
        }
        if(test.Error?(module.Success||!strstr(module.Error.CStr(),test.Error)):!module.Success)
        {fprintf(stderr,"FAIL %s optimized=%d: %s\n",test.Name,optimized,module.Error.CStr());return 1;}
    }
    const char* runtime=R"VS(
library FlowRuntime {
 int Count = 0;
 node Touch(){int.Assign(Count,1);}
 node NoFallthrough(out int result){node initial=int.Assign(Count,0);Branch(initial.then,true){true:{int.Assign(result,Count);}false:{int.Assign(result,Count);}} node unused=Touch();}
 node Produce(out int value) { int.Assign(value,7); }
 node Value(in int input,out int value){int.Assign(value,input);}
 node ScopedSiblings(out int result){local{int first=0;}node seq=Sequence(execute){then 0:{node cell=Value(11);int.Assign(first,cell.value);}then 1:{node cell=Value(22);int.Assign(result,int.Add(int.Mul(first,100),cell.value));}}}
 node ScopedPure(out int result){local{int first=0;}node seq=Sequence(execute){then 0:{node cell=int.Add(1,2);int.Assign(first,cell.value);}then 1:{node cell=int.Add(4,5);int.Assign(result,int.Add(int.Mul(first,100),cell.value));}}}
 node ScopedBranch(in bool condition,out int value){Branch(execute,condition){true:{node cell=Value(11);int.Assign(value,cell.value);}false:{node cell=Value(22);int.Assign(value,cell.value);}}}
 node ScopedTrue(out int result){node chosen=ScopedBranch(true);int.Assign(result,chosen.value);}
 node ScopedFalse(out int result){node chosen=ScopedBranch(false);int.Assign(result,chosen.value);}
 node ScopedExec(out int result){local{int first=0;}node seq=Sequence(execute){then 0:{node cell=Value(11);Branch(cell.then,true){true:{int.Assign(first,cell.value);}false:{}}}then 1:{node cell=Value(22);Branch(cell.then,true){true:{int.Assign(result,int.Add(int.Mul(first,100),cell.value));}false:{}}}}}
 node Straight(out int result) { node p=Produce(); int.Assign(result,p.value); }
 node Merge(out int result){node b=Branch(execute,true){true:{goto p.exec;}false:{goto p.exec;}}node p=Produce();int.Assign(result,p.value);}
 node ByExec(out int result) { goto p.exec; node p=Produce(); int.Assign(result,p.value); }
 node Conditional(out int result) { Branch(execute,true) { true:{int.Assign(result,11);} false:{int.Assign(result,99);} } }
 node Loop(out int result) { node initial=int.Assign(result,0);node loop=ForLoop(initial.then,1,4) {LoopBody:{int.Assign(result,int.Add(result,loop.Index));} Completed:{int.Assign(result,int.Add(result,100));}} }
}
)VS";
    struct Check{const char* Name;int Value;};const Check checks[]={{"ScopedSiblings",1122},{"ScopedPure",309},{"ScopedTrue",11},{"ScopedFalse",22},{"ScopedExec",1122},{"Merge",7},{"NoFallthrough",0},{"Straight",7},{"ByExec",7},{"Conditional",11},{"Loop",110}};
    for(int optimized=0;optimized<2;++optimized)
    {
        Source parsed;parsed.Parshe(Text(runtime));auto source=StandardLibrary::Compose(parsed,standard);auto module=NodeLowerer::LowerModule(source,optimized!=0);
        if(!module.Success){fprintf(stderr,"RUNTIME LOWER: %s\n",module.Error.CStr());return 1;}
        VoidScriptRuntime::ModuleInstance vm;if(!vm.Bind(module,source)){fprintf(stderr,"RUNTIME BIND: %s\n",vm.Error().CStr());return 1;}
        for(const auto& check:checks){int result=-1;void* args[]={&result};if(vm.Invoke("FlowRuntime",check.Name,args,1)!=VoidScriptRuntime::ExecutionState::Completed||result!=check.Value){fprintf(stderr,"VM %s: got %d expected %d: %s\n",check.Name,result,check.Value,vm.Error().CStr());return 1;}}
        CppGenerator::Options options;options.EmitProgramMain=false;options.FullyOptimize=optimized!=0;
        for(const auto& check:checks){Text name("FlowRuntime.");name.Append(check.Name);options.Roots.Add(name);}
        auto cpp=CppGenerator::Generate(module,source,options);if(!cpp.Success){fprintf(stderr,"CPP: %s\n",cpp.Error.CStr());return 1;}
        Text driver=cpp.Source;driver.Append("\nint main(){int result;\n");
        for(const auto& check:checks){driver.Append("result=-1;VoidScriptGenerated::FlowRuntime_2E");driver.Append(check.Name);driver.Append("(result);if(result!=");char number[32];snprintf(number,sizeof(number),"%d",check.Value);driver.Append(number);driver.Append(")return 1;\n");}
        driver.Append("return 0;}\n");FILE* out=fopen(optimized?"Cache/ExecFlow/Optimized.cpp":"Cache/ExecFlow/Raw.cpp","wb");if(!out)return 2;fwrite(driver.CStr(),1,driver.Length(),out);fclose(out);
    }
    printf("EXEC_FLOW_PASS %zu positive/negative cases in raw and optimized lowering\n",sizeof(tests)/sizeof(tests[0]));return 0;
}

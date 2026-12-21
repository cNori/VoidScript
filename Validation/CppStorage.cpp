#include "Core/Graph/CppGenerator.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Core/ASM/Optimizer.h"
#include <assert.h>
#include <fstream>
#include <stdio.h>
using Text = AssemblyProgram::Text;
using namespace VoidScriptRuntime;
int main()
{
    AssemblyProgram malformed;
    malformed.Code.Add(AssemblyInstruction{});
    malformed.Code[0].Kind = AssemblyInstruction::Move;
    malformed.Origins.Add({});
    size_t rejectedMoves = 0, rejectedCopies = 0;
    Text rejectedError;
    assert(!AssemblyOptimizer::OptimizeRegisterCopies(malformed, true, rejectedMoves, rejectedCopies, rejectedError));
    assert(malformed.Code.Count() == 1 && malformed.Code[0].Paramiters.Count() == 0);
    Source source;
    source.Parshe(Text(R"VS(
graph AccessCase {
    int X=3; int Y=4;
    asm Make() { load r0,Globals.Destroys; store r0,Globals.SeenByMake; load r0,Globals.Makes; add r0,r0,1; store r0,Globals.Makes; ret; }
    node Copy(in const AccessCase& source) {}
    asm Destroy() { load r0,this.X; store r0,Globals.LastX; load r0,Globals.Destroys; add r0,r0,1; store r0,Globals.Destroys; ret; }
    asm CopyChain(in int offsetX) { load r0,this.X; load r1,offsetX; add r2,r0,r1; move r3,r2; move r0,r3; store r0,this.X; ret; }
    asm Pair(out int value) { load r0,this.X; load r1,this.Y; add r0,r0,r1; store r0,value; ret; }
    asm Change() { move r0,10; store r0,this.X; move r0,20; store r0,this.Y; ret; }
    asm Recreate() {
        call AccessCase.Destroy,this;
        load r0,this.IsValid; store r0,Globals.DestroyWasValid;
        call AccessCase.Make,this;
        load r0,this.RefCount; store r0,Globals.ActiveCount;
        ret;
    }
    asm EndSelf() { call AccessCase.Destroy,this; ret; }
    asm Boundary(out int value) {
        load r0,this.X; load r1,this.Y;
        call AccessCase.Recreate,this;
        load r0,this.X; load r1,this.Y; add r0,r0,r1; store r0,value; ret;
    }
    asm Optional(in bool read, out int value) {
        load r5,read; jump r5,yes; move r0,0; store r0,value; ret;
    yes: load r0,this.X; load r1,this.Y; add r0,r0,r1; store r0,value; ret;
    }
    asm Loop(out int value) {
        move r3,0;
    again:
        load r0,this.X; load r1,this.Y; add r0,r0,r1; store r0,this.X;
        add r3,r3,1; lthan r4,r3,3; jump r4,again;
        load r0,this.X; store r0,value; ret;
    }
}
library Globals { bool DestroyWasValid=true; ulong ActiveCount=0ul; int SeenByMake=0; int Makes=0; int Destroys=0; int LastX=0; int Value=6; asm Read(out int value) { load r0,Value; store r0,value; ret; } }
)VS"));
    assert(!source.HasErrors());
    auto module = NodeLowerer::LowerModule(source, false);
    if (!module.Success)
    {
        puts(module.Error.CStr());
        return 1;
    }
    ModuleInstance vm;
    if (!vm.Bind(module, source) || !vm.CreateRoot("AccessCase"))
    {
        puts(vm.Error().CStr());
        return 3;
    }
    int result = 0;
    void* args[] = {&result};
    assert(vm.InvokeObject(*vm.Root(), "Pair", args, 1) == ExecutionState::Completed && result == 7);
    assert(vm.InvokeObject(*vm.Root(), "Change") == ExecutionState::Completed);
    assert(vm.InvokeObject(*vm.Root(), "Pair", args, 1) == ExecutionState::Completed && result == 30);
    assert(vm.InvokeObject(*vm.Root(), "Boundary", args, 1) == ExecutionState::Completed && result == 7);
    assert(vm.Root()->IsValid() && vm.Root()->RefCount() == 1);
    assert(vm.InvokeObject(*vm.Root(), "Loop", args, 1) == ExecutionState::Completed && result == 15);
    for (auto& function : module.Functions)
        if (function.Owner.Equals(Text("AccessCase")) && function.Name.Equals(Text("CopyChain")))
        {
            auto raw = function, rewritten = function;
            size_t removed = 0, propagated = 0;
            Text error;
            assert(AssemblyOptimizer::OptimizeRegisterCopies(raw, false, removed, propagated, error));
            assert(removed == 0); // Keep the observable raw register bank.
            assert(AssemblyOptimizer::OptimizeRegisterCopies(rewritten, true, removed, propagated, error));
            assert(removed == 2 && rewritten.Code.Count() + 2 == function.Code.Count());
            bool storedProducer = false;
            for (const auto& op : rewritten.Code)
                if (op.Kind == AssemblyInstruction::Store && op.Paramiters[0].ParamiterText.Equals(Text("r2")))
                    storedProducer = true;
            assert(storedProducer);
            // Execute the rewritten instruction body, not generated C++.
            function = static_cast<AssemblyProgram&&>(rewritten);
            NodeLowerer::BindOperands(function);
        }
    ModuleInstance compactVM;
    assert(compactVM.Bind(module, source) && compactVM.CreateRoot("AccessCase"));
    int offset = 5;
    void* offsetArgs[] = {&offset};
    assert(compactVM.InvokeObject(*compactVM.Root(), "CopyChain", offsetArgs, 1) == ExecutionState::Completed);
    assert(*static_cast<int*>(compactVM.Member(compactVM.Root()->Identity(), "X").Address) == 8);
    const auto lifecycle = [&](const NodeLowerer::Module& sample)
    {
        ModuleInstance runtime;
        assert(runtime.Bind(sample, source) && runtime.CreateRoot("AccessCase"));
        const auto global = [&](const char* name) -> int&
        {
            auto cell = runtime.Storage(name);
            assert(cell.Address);
            return *static_cast<int*>(cell.Address);
        };
        const auto call = [&](const char* name, void* const* values = nullptr, size_t count = 0)
        {
            auto status = runtime.InvokeObject(*runtime.Root(), name, values, count);
            if (status != ExecutionState::Completed)
            {
                puts(runtime.Error().CStr());
                fflush(stdout);
            }
            assert(status == ExecutionState::Completed);
        };
        call("Make");
        int sum = 0;
        void* output[] = {&sum};
        for (int n = 0; n < 33; ++n)
        {
            call("Change");
            call("Boundary", output, 1);
            assert(sum == 7 && runtime.Root()->IsValid() && runtime.Root()->RefCount() == 1);
            auto valid = runtime.Storage("Globals_DestroyWasValid"), active = runtime.Storage("Globals_ActiveCount");
            assert(valid.Address && valid.Size == sizeof(bool) && !*static_cast<bool*>(valid.Address));
            assert(active.Address && active.Size == sizeof(uint64_t) && *static_cast<uint64_t*>(active.Address) == 1);
            assert(global("Globals_Makes") == n + 2 && global("Globals_Destroys") == n + 1 &&
                   global("Globals_LastX") == 10 && global("Globals_SeenByMake") == n + 1);
        }
        call("Change");
        GraphLifetime::Reference alias = *runtime.Root();
        assert(alias.RefCount() == 2);
        call("Boundary", output, 1);
        assert(sum == 7 && runtime.Root()->RefCount() == 1 && alias.RefCount() == 1);
        assert(global("Globals_Makes") == 35 && global("Globals_Destroys") == 33);
        assert(runtime.InvokeObject(alias, "Pair", output, 1) == ExecutionState::Completed && sum == 30);
        alias.Reset();
        assert(global("Globals_Destroys") == 34 && global("Globals_LastX") == 10);
        call("EndSelf");
        assert(!runtime.Root()->IsValid() && global("Globals_Destroys") == 35);
    };
    lifecycle(module);
    auto optimizedModule = NodeLowerer::LowerModule(source, true);
    assert(optimizedModule.Success);
    lifecycle(optimizedModule);
    const char* runner = R"CPP(
int main(){using namespace VoidScriptGenerated;int result=0;
AccessCase object(vs_null_graph);object.Make();object.Pair(result);assert(result==7);
object.Change();object.Pair(result);assert(result==30);
object.Boundary(result);assert(result==7);object.Loop(result);assert(result==15);
AccessCase invalid(vs_null_graph);invalid.Optional(false,result);assert(result==0);
object.Optional(true,result);assert(result==19);
for(int n=0;n<32;++n){object.Change();object.Boundary(result);assert(result==7);
assert(VoidScriptRuntime::GraphObjectStorage::Count(object.__Object)==1 && !Globals_DestroyWasValid && Globals_ActiveCount==1);}
assert(Globals_Makes==34 && Globals_Destroys==33 && Globals_LastX==10 && Globals_SeenByMake==33);
object.Change();AccessCase alias(vs_null_graph);
alias.__Object=VoidScriptRuntime::GraphObjectStorage::Retain(object.__Object);
assert(VoidScriptRuntime::GraphObjectStorage::Count(object.__Object)==2);
object.Boundary(result);assert(result==7 && Globals_Makes==35 && Globals_Destroys==33);
assert(VoidScriptRuntime::GraphObjectStorage::Count(object.__Object)==1 && VoidScriptRuntime::GraphObjectStorage::Count(alias.__Object)==1);
alias.Pair(result);assert(result==30);alias.Destroy();assert(Globals_Destroys==34 && Globals_LastX==10);
Globals_2ERead(result);assert(result==6);object.EndSelf();assert(!VoidScriptRuntime::GraphObjectStorage::Valid(object.__Object) && Globals_Destroys==35);return 0;}
)CPP";
    for (bool optimize : {false, true})
    {
        CppGenerator::Options options;
        options.EmitProgramMain = false;
        options.OptimizeStorageAccess = optimize;
        auto cpp = CppGenerator::Generate(module, source, options);
        if (!cpp.Success)
        {
            puts(cpp.Error.CStr());
            return 2;
        }
        assert(!strstr(cpp.Source.CStr(), "vs_jit_") && !strstr(cpp.Source.CStr(), "VE_BindFunctionState"));
        assert((strstr(cpp.Source.CStr(), "__ve_receiver_data->X") != nullptr) == optimize);
        std::ofstream out(optimize ? "Cache/Core/Storage.After.cpp" : "Cache/Core/Storage.Before.cpp");
        out << cpp.Source.CStr() << runner;
    }
    CppGenerator::Options finalOptions;
    finalOptions.FinalCompile = true;
    finalOptions.EmitProgramMain = false;
    auto finalCode = CppGenerator::Generate(optimizedModule, source, finalOptions);
    assert(finalCode.Success && !strstr(finalCode.Source.CStr(), "vs_jit_") &&
           !strstr(finalCode.Source.CStr(), "VE_BindFunctionState") &&
           !strstr(finalCode.Source.CStr(), "VE_GetNativeModule"));
    std::ofstream("Cache/Core/Storage.Final.cpp") << finalCode.Source.CStr() << runner;
    auto deferred = NodeLowerer::LowerModule(source, false, nullptr, false, true);
    assert(deferred.Success && deferred.HasDeferredBodies &&
           !CppGenerator::Generate(deferred, source, finalOptions).Success);
    finalOptions.BorrowedNativeState = true;
    assert(!CppGenerator::Generate(module, source, finalOptions).Success);
    finalOptions.BorrowedNativeState = false;
    finalOptions.EmitNativeModule = true;
    assert(!CppGenerator::Generate(module, source, finalOptions).Success);
    puts(
        "Lifecycle parity: raw/optimized VM passed 34 recreations, caller handle replacement, 35 Make/Destroy pairs, immediate destruction, shared aliases and active-call destruction; native variants generated.");
}

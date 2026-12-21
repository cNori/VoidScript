#include "Core/Graph/Lowering.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Core/Graph/CppGenerator.h"
#include "Diagnostic.h"
#include <assert.h>
#include <stdio.h>
using Text = AssemblyProgram::Text;
using namespace VoidScriptRuntime;
Source Parse(const char* body)
{
    Source s;
    s.Parshe(Text(body));
    if (s.HasErrors())
    {
        for (size_t n = 0; n < Diagnostic::Count(); ++n)
            puts(Diagnostic::Get(n).CStr());
        abort();
    }
    return s;
}
const AssemblyProgram& Find(const NodeLowerer::Module& m, const char* name)
{
    for (const auto& f : m.Functions)
        if (f.Name.Equals(Text(name)))
            return f;
    abort();
}
int main()
{
    auto source = Parse(R"(
library Test {
 int State=4;
 asm Helper(out int value){load r0,State;add r0,r0,3;store r0,value;ret;}
 asm Run(out int result){call Test.Helper,result;ret;}
 asm Unused(){add r0,notDeclared,1;ret;}
})");
    auto module = NodeLowerer::LowerModule(source, false, nullptr, false, true);
    if (!module.Success)
    {
        puts(module.Error.CStr());
        return 1;
    }
    assert(module.HasDeferredBodies);
    for (const auto& f : module.Functions)
        assert(f.IsDeferred && f.Code.Count() == 0);
    ModuleInstance vm;
    assert(vm.Bind(module, source));
    assert(vm.CompiledFunctionCount() == 0);
    int value = 0;
    void* args[] = {&value};
    auto state = vm.Invoke("Test", "Run", args, 1);
    if (state != ExecutionState::Completed)
    {
        puts(vm.Error().CStr());
        return 2;
    }
    assert(value == 7);
    assert(vm.CompiledFunctionCount() == 2);
    AssemblyProgram request;
    while (vm.TakeOptimizationRequest(request))
    {
        auto optimized = NodeLowerer::CompileFunction(source, request, true);
        if (!optimized.Success)
        {
            puts(optimized.Error.CStr());
            return 3;
        }
        assert(vm.InstallOptimized(request, static_cast<AssemblyProgram&&>(optimized.Optimized)));
    }
    value = 0;
    assert(vm.Invoke("Test", "Run", args, 1) == ExecutionState::Completed && value == 7);
    auto closure = NodeLowerer::CompileReachable(module, source, Find(module, "Run"));
    if (!closure.Success)
    {
        puts(closure.Error.CStr());
        return 4;
    }
    assert(closure.Functions.Count() == 2);
    for (const auto& f : closure.Functions)
        assert(f.IsOptimized && !f.IsDeferred);
    auto version = NodeLowerer::FunctionVersion::Capture(closure, source);
    assert(version.Matches(module, source));
    auto unrelated = Parse(
        R"(library Test {int State=4;asm Helper(out int value){load r0,State;add r0,r0,3;store r0,value;ret;}asm Run(out int result){call Test.Helper,result;ret;}asm Unused(){ret;}})");
    auto next = NodeLowerer::LowerModule(unrelated, false, nullptr, false, true);
    assert(next.Success && version.Matches(next, unrelated));
    auto edited = Parse(
        R"(library Test {int State=4;asm Helper(out int value){load r0,State;add r0,r0,8;store r0,value;ret;}asm Run(out int result){call Test.Helper,result;ret;}asm Unused(){ret;}})");
    auto dirty = NodeLowerer::LowerModule(edited, false, nullptr, false, true);
    assert(dirty.Success && !version.Matches(dirty, edited));
    ModuleInstance replacement;
    assert(replacement.Bind(dirty, edited));
    assert(replacement.MoveStateFrom(vm));
    assert(replacement.CompiledFunctionCount() == 0);
    value = 0;
    assert(replacement.Invoke("Test", "Run", args, 1) == ExecutionState::Completed && value == 12);
    assert(replacement.Invoke("Test", "Unused") == ExecutionState::Completed);
    assert(vm.Invoke("Test", "Unused") == ExecutionState::Failed);
    assert(strstr(vm.Error().CStr(), "notDeclared"));
    // A replacement is prepared without pausing or mutating the running revision.
    auto entered = vm.CompiledSnapshot();
    ModuleInstance ready;
    assert(ready.Bind(dirty, edited));
    assert(ready.PrepareReplacement(entered));
    assert(ready.CompiledFunctionCount() == 2);
    for (const auto& function : ready.CompiledSnapshot().Functions)
        assert(!function.IsOptimized);
    auto broken = Parse(R"(library Test {
        int State=4;
        asm Helper(out int value){add r0,missing,3;store r0,value;ret;}
        asm Run(out int result){call Test.Helper,result;ret;}
        asm Unused(){ret;}
    })");
    auto brokenModule = NodeLowerer::LowerModule(broken, false, nullptr, false, true);
    assert(brokenModule.Success);
    ModuleInstance rejected;
    assert(rejected.Bind(brokenModule, broken));
    assert(!rejected.PrepareReplacement(entered));
    value = 0;
    assert(vm.Invoke("Test", "Run", args, 1) == ExecutionState::Completed && value == 7);
    struct SwapAttempt
    {
        ModuleInstance *Current, *Next;
        bool Called = false;
    } attempt{&vm, &ready};
    vm.SetCompiledDispatcher(
        [](void* context, const AssemblyProgram& function, uintptr_t, void* const*, size_t, ExecutionState&) -> bool
        {
            auto& attempt = *static_cast<SwapAttempt*>(context);
            if (function.Name.Equals(Text("Run")))
            {
                attempt.Called = true;
                assert(!attempt.Current->CanReplace());
                assert(!attempt.Next->MoveStateFrom(*attempt.Current));
            }
            return false;
        },
        &attempt);
    value = 0;
    assert(vm.Invoke("Test", "Run", args, 1) == ExecutionState::Completed && value == 7 && attempt.Called);
    vm.SetCompiledDispatcher(nullptr, nullptr);
    assert(vm.CanReplace() && ready.CanReplace());
    assert(ready.MoveStateFrom(vm));
    value = 0;
    assert(ready.Invoke("Test", "Run", args, 1) == ExecutionState::Completed && value == 12);
    assert(ready.CompiledFunctionCount() == 2);
    auto packed = Parse(R"(
asm PackedRun(in bit[9]& Count, in bit[64]& Word, in bit[65]& Flags, out int result) {
        move r0, 1023u; store r0, Count;
        move r0, 0; store r0, Count[7];
        move r5, 8; load r0, Count[r5]; equal r1, r0, 1b;
        move r5, 63; move r0, 1; store r0, Word[r5];
        load r0, Word[r5]; equal r6, r0, 1b;
        move r0, 0; store r0, Word[62];
        load r0, Word[62]; equal r7, r0, 0b;
        move r4, 64; move r0, 1; store r0, Flags[63]; store r0, Flags[r4];
        load r0, Flags[63]; equal r2, r0, 1b;
        load r0, Flags[r4]; equal r3, r0, 1b;
        and r1, r1, r2; and r1, r1, r3; and r1, r1, r6; and r1, r1, r7; store r1, result; ret;
    }
)");
    const auto packedModule = NodeLowerer::LowerModule(packed, true);
    assert(packedModule.Success);
    const auto assembly = Find(packedModule, "PackedRun").GenerateStructured(false);
    assert(strstr(assembly.CStr(), "bit[9]") && strstr(assembly.CStr(), "bit[65]"));
    auto roundTrip = Parse(assembly.CStr());
    const auto reloaded = NodeLowerer::LowerModule(roundTrip, false, nullptr, false, true);
    assert(reloaded.Success);
    ModuleInstance packedVm;
    assert(packedVm.Bind(reloaded, roundTrip) && packedVm.CompiledFunctionCount() == 0);
    uint16_t packedCount = 0;
    uint64_t packedWord = (UINT64_C(1) << 62) | 3;
    uint8_t packedFlags[9]{};
    void* packedArgs[] = {&packedCount, &packedWord, &packedFlags, &value};
    value = 0;
    assert(packedVm.Invoke("", "PackedRun", packedArgs, 4) == ExecutionState::Completed && value == 1);
    assert(packedCount == 383 && packedWord == ((UINT64_C(1) << 63) | 3) &&
           packedFlags[7] == 0x80 && packedFlags[8] == 1);
    assert(packedVm.CompiledFunctionCount() == 1);
    AssemblyProgram packedRequest;
    assert(packedVm.TakeOptimizationRequest(packedRequest));
    auto packedOptimized = NodeLowerer::CompileFunction(roundTrip, packedRequest, true);
    assert(packedOptimized.Success &&
           packedVm.InstallOptimized(packedRequest, static_cast<AssemblyProgram&&>(packedOptimized.Optimized)));
    value = 0;
    assert(packedVm.Invoke("", "PackedRun", packedArgs, 4) == ExecutionState::Completed && value == 1);
    assert(packedCount == 383 && packedWord == ((UINT64_C(1) << 63) | 3) &&
           packedFlags[7] == 0x80 && packedFlags[8] == 1);
    auto bounds = Parse(R"(
asm ReadBit(in const bit[5]& bits, in int index, out bit result) {
    load r0, bits[index]; store r0, result; ret;
}
)");
    const auto boundsModule = NodeLowerer::LowerModule(bounds, false);
    assert(boundsModule.Success);
    ModuleInstance boundsVm;
    assert(boundsVm.Bind(boundsModule, bounds));
    uint8_t fiveBits = 16, selected = 0;
    int index = 4;
    void* boundsArgs[] = {&fiveBits, &index, &selected};
    assert(boundsVm.Invoke("", "ReadBit", boundsArgs, 3) == ExecutionState::Completed && selected == 1);
    index = 5;
    assert(boundsVm.Invoke("", "ReadBit", boundsArgs, 3) == ExecutionState::Failed);
    index = -1;
    assert(boundsVm.Invoke("", "ReadBit", boundsArgs, 3) == ExecutionState::Failed);
    puts("Packed bitfields survived VoidAssembly round-trip, lazy linking and optimization. Bounds checks passed.");
    puts(
        "Per-function JIT: lazy entry, safe exit swap, unoptimized replacement, rejected edit fallback, dependencies and state passed.");
}

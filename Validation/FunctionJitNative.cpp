#include <windows.h>
#include "Core/Runtime/NativeModule.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Core/Runtime/WildcardValue.h"
#include "FunctionJitFixture.h"
#include <assert.h>
#include <stdio.h>
using Text = AssemblyProgram::Text;
using namespace VoidScriptRuntime;
static size_t ResolveCalls = 0, RejectResolveAt = SIZE_MAX;
void* Resolve(void* data, const char* name, size_t size, size_t alignment)
{
    if (++ResolveCalls == RejectResolveAt)
        return nullptr;
    auto state = static_cast<ModuleInstance*>(data)->Storage(name);
    return state.Address && state.Size == size && reinterpret_cast<uintptr_t>(state.Address) % alignment == 0
               ? state.Address
               : nullptr;
}
struct Unit
{
    HMODULE Handle;
    const VE_NativeModule* API;
    void* Context;
    explicit Unit(const char* path)
    {
        Handle = LoadLibraryA(path);
        assert(Handle);
        auto get = reinterpret_cast<VE_GetNativeModule>(GetProcAddress(Handle, "VE_GetNativeModule_v2"));
        assert(get);
        API = get();
        assert(VE_NativeModule::Valid(API));
        Context = API->Create();
        assert(Context);
    }
    bool TryBind(ModuleInstance& vm)
    {
        auto bind = reinterpret_cast<VE_BindFunctionState>(GetProcAddress(Handle, "VE_BindFunctionState_v1"));
        return bind && bind(&vm, Resolve);
    }
    void Bind(ModuleInstance& vm)
    {
        auto bind = reinterpret_cast<VE_BindFunctionState>(GetProcAddress(Handle, "VE_BindFunctionState_v1"));
        assert(bind && bind(&vm, Resolve));
        API->BindMemory(&vm.Memory());
    }
    ~Unit()
    {
        API->Release(Context);
        FreeLibrary(Handle);
    }
};
struct DispatchContext
{
    Unit* Code;
    int Calls = 0;
};
bool Dispatch(void* data,
              const AssemblyProgram& signature,
              uintptr_t receiver,
              void* const* args,
              size_t count,
              ExecutionState& state)
{
    if (!signature.Owner.Equals(Text("Counter")) || !signature.Name.Equals(Text("Step")))
        return false;
    auto& context = *static_cast<DispatchContext*>(data);
    ++context.Calls;
    auto object = SharedGraphControl::View(SharedGraphControl::FromSlot(reinterpret_cast<void**>(receiver)));
    state = context.Code->API->Invoke(&object, "Counter", "Step", args, count) ? ExecutionState::Completed
                                                                               : ExecutionState::Failed;
    return true;
}
int main()
{
    Source source;
    source.Parshe(Text(FunctionJitFixture));
    auto module = NodeLowerer::LowerModule(source, false, nullptr, false, true);
    assert(module.Success);
    ModuleInstance vm;
    assert(vm.Bind(module, source) && vm.CreateRoot("Counter"));
    auto any = vm.Storage("Shared_Any");
    assert(any.Address);
    int payload = 37;
    auto* wildcard = static_cast<WildcardValue*>(any.Address);
    auto integer = TypeInfo::FromName("int");
    assert(wildcard->Assign(integer, &payload, sizeof(payload), alignof(int), false));
    const void* original = wildcard->Data();
    {
        Unit update("Cache/Core/Update.Jit.dll"), step("Cache/Core/Step.Jit.dll");
        assert(!update.API->Invoke(update.Context, "Shared", "Update", nullptr, 0));
        update.Bind(vm);
        step.Bind(vm);
        ResolveCalls = 0;
        assert(update.API->Invoke(update.Context, "Shared", "Update", nullptr, 0));
        auto scalar = vm.Storage("Shared_State");
        if (!scalar.Address)
            scalar = vm.Storage("Shared.State");
        assert(scalar.Address && *static_cast<int*>(scalar.Address) == 7);
        auto pair = vm.Storage("Shared_Data");
        if (!pair.Address)
            pair = vm.Storage("Shared.Data");
        assert(pair.Address && *static_cast<int*>(pair.Address) == 7);
        auto valid = vm.Storage("Shared_Valid");
        assert(valid.Address && *static_cast<bool*>(valid.Address));
        auto enabled = vm.Storage("Shared_Enabled");
        auto count = vm.Storage("Shared_Count");
        auto flags = vm.Storage("Shared_Flags");
        auto word = vm.Storage("Shared_Word");
        assert(enabled.Address && enabled.Size == 1 && *static_cast<uint8_t*>(enabled.Address) == 1);
        assert(count.Address && count.Size == 2 && *static_cast<uint16_t*>(count.Address) == 257);
        assert(flags.Address && flags.Size == 9);
        assert(word.Address && word.Size == 8 && *static_cast<uint64_t*>(word.Address) == ((UINT64_C(1) << 63) | 2));
        auto* bytes = static_cast<uint8_t*>(flags.Address);
        assert(bytes[0] == 5 && bytes[7] == 0x80 && bytes[8] == 1);
        assert(wildcard->Data() == original && *static_cast<const int*>(wildcard->Data()) == 37);
        assert(ResolveCalls == 0); // Executing native code must not resolve globals by name.
        ModuleInstance rejected;
        assert(rejected.Bind(module, source));
        ResolveCalls = 0;
        RejectResolveAt = 2; // The first address resolves: failure must not partially publish it.
        assert(!update.TryBind(rejected));
        RejectResolveAt = SIZE_MAX;
        ResolveCalls = 0;
        assert(update.API->Invoke(update.Context, "Shared", "Update", nullptr, 0));
        assert(*static_cast<int*>(scalar.Address) == 10 && *static_cast<int*>(pair.Address) == 9);
        assert(*static_cast<int*>(rejected.Storage("Shared_State").Address) == 4 && ResolveCalls == 0);
        *static_cast<int*>(scalar.Address) = 7;
        *static_cast<int*>(pair.Address) = 7;
        DispatchContext dispatch{&step};
        vm.SetCompiledDispatcher(Dispatch, &dispatch);
        assert(vm.InvokeObject(*vm.Root(), "Step") == ExecutionState::Completed && dispatch.Calls == 1);
        assert(vm.CompiledFunctionCount() == 0);
        vm.SetCompiledDispatcher(nullptr, nullptr);
        auto field = vm.Member(vm.Root()->Identity(), "Value");
        assert(field.Address && *static_cast<int*>(field.Address) == 2);
        auto graphCount = vm.Member(vm.Root()->Identity(), "Count");
        auto graphFlags = vm.Member(vm.Root()->Identity(), "Flags");
        assert(graphCount.Address && graphCount.Size == 2 && graphCount.BitWidth == 9 &&
               *static_cast<uint16_t*>(graphCount.Address) == 0);
        assert(graphFlags.Address && graphFlags.Size == 9 && static_cast<uint8_t*>(graphFlags.Address)[8] == 1);
        assert(vm.InvokeObject(*vm.Root(), "Step") == ExecutionState::Completed &&
               *static_cast<int*>(field.Address) == 3 && *static_cast<uint16_t*>(graphCount.Address) == 1);
        vm.SetCompiledDispatcher(Dispatch, &dispatch);
        assert(vm.InvokeObject(*vm.Root(), "Step") == ExecutionState::Completed &&
               *static_cast<int*>(field.Address) == 4 && dispatch.Calls == 2);
        vm.SetCompiledDispatcher(nullptr, nullptr);
        // Rebind the SAME loaded functions to a replacement, preserving live storage.
        ModuleInstance replacement;
        assert(replacement.Bind(module, source) && replacement.CreateRoot("Counter") && replacement.MoveStateFrom(vm));
        const auto reboundFlags = replacement.Storage("Shared_Flags");
        assert(reboundFlags.Address && reboundFlags.Size == 9 &&
               static_cast<uint8_t*>(reboundFlags.Address)[7] == 0x80 &&
               static_cast<uint8_t*>(reboundFlags.Address)[8] == 1);
        update.Bind(replacement);
        step.Bind(replacement);
        assert(update.API->Invoke(update.Context, "Shared", "Update", nullptr, 0));
        auto state = replacement.Storage("Shared_State");
        if (!state.Address)
            state = replacement.Storage("Shared.State");
        assert(state.Address && *static_cast<int*>(state.Address) == 10);
        assert(step.API->Invoke(replacement.Root(), "Counter", "Step", nullptr, 0));
        auto value = replacement.Member(replacement.Root()->Identity(), "Value");
        assert(value.Address && *static_cast<int*>(value.Address) == 5);
        auto replacedCount = replacement.Member(replacement.Root()->Identity(), "Count");
        auto replacedFlags = replacement.Member(replacement.Root()->Identity(), "Flags");
        if (!replacedCount.Address || *static_cast<uint16_t*>(replacedCount.Address) != 3)
        {
            printf("Rebound bitfield value was %u\n", replacedCount.Address
                       ? unsigned(*static_cast<uint16_t*>(replacedCount.Address)) : UINT32_MAX);
            return 1;
        }
        assert(replacedFlags.Address && static_cast<uint8_t*>(replacedFlags.Address)[8] == 1);
    }
    puts("Native JIT, interpreter and live rebind passed for scalar, struct, Wildcard, graph and packed bitfield storage.");
}

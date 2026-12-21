#pragma once
#include "Interpreter.h"
#include "GraphLifetime.h"
#include "../Graph/Lowering.h"
#include "VE_Reflect.h"
namespace VoidScriptRuntime
{
    // Generic program storage and graph ownership. No Flax or application-specific names.
    class VOID_SCRIPT_CORE_API ModuleInstance
    {
        struct Impl;
        Impl* _impl = nullptr;

    public:
        using Text = AssemblyProgram::Text;
        using NativeResolver = const VE_Reflect::Function* (*)(void*, const AssemblyProgram::Callee&, Text&);
        ModuleInstance() = default;
        ~ModuleInstance();
        ModuleInstance(const ModuleInstance&) = delete;
        ModuleInstance& operator=(const ModuleInstance&) = delete;
        bool Bind(const NodeLowerer::Module&, const Source&, NativeResolver = nullptr, void* context = nullptr);
        ExecutionState Invoke(const char* owner, const char* method, void* const* args = nullptr, size_t count = 0);
        ExecutionState InvokeEntry(
            const char* owner, const char* method, const char* entry, void* const* args = nullptr, size_t count = 0);
        ExecutionState InvokeGraphEntry(
            uintptr_t graph, const char* method, const char* entry, void* const* args = nullptr, size_t count = 0);
        bool Prepare(const char* owner, const char* method);
        // Precompile previously used functions and retained callees without executing user code.
        bool PrepareReplacement(const NodeLowerer::Module& previous);
        bool CanReplace() const;
        // Called by the host at an execution safe point. Requests are immutable snapshots.
        bool TakeOptimizationRequest(AssemblyProgram& signature);
        bool InstallOptimized(const AssemblyProgram& signature, AssemblyProgram body);
        size_t CompiledFunctionCount() const;
        NodeLowerer::Module CompiledSnapshot() const;
        using CompiledDispatcher = bool (*)(void*, const AssemblyProgram&, uintptr_t,
                                           void* const*, size_t, ExecutionState&);
        void SetCompiledDispatcher(CompiledDispatcher, void* context);
        bool CreateRoot(const char* type);
        GraphLifetime::Reference* Root() const;
        bool PrepareObject(GraphLifetime::Reference&, const char* method);
        // Object is the same storage as a generated C++ graph wrapper; no handle conversion.
        ExecutionState InvokeObject(GraphLifetime::Reference& object,
                                    const char* method,
                                    void* const* args = nullptr,
                                    size_t count = 0);
        ExecutionState InvokeGraph(uintptr_t graph, const char* method, void* const* args = nullptr, size_t count = 0);
        bool MoveStateFrom(ModuleInstance& previous);
        RuntimeStorage Storage(const char* global) const;
        RuntimeStorage Member(uintptr_t graph, const char* field) const;
        const VE_TypeInfo* FindType(const char* name) const;
        const VE_TypeInfoModule& Types() const;
        bool AcquireGraphReference(uintptr_t graph, GraphLifetime::Reference& output);
        MemoryHeap& Memory();
        const Text& Error() const;
    };
} // namespace VoidScriptRuntime

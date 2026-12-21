#pragma once
#include "CallBindings.h"
#include "MemoryHeap.h"
#include <stdint.h>

namespace VoidScriptRuntime
{
    // Register words contain raw bits. The tag describes how an instruction reads
    // those bits; native calls still receive real addresses, not boxed VM values.
    enum class Scalar : unsigned char
    {
        Unset,
        I8,
        U8,
        I16,
        U16,
        I32,
        U32,
        I64,
        U64,
        F16,
        F32,
        F64,
        Boolean,
        Pointer,
        Opaque
    };
    struct RuntimeStorage
    {
        void* Address = nullptr;
        size_t Size = 0;
        Scalar Type = Scalar::Unset;
        bool ReadOnly = false;
        unsigned BitOffset = 0, BitWidth = 0;
        bool IsBitSlice = false;
    };
    struct RegisterWord
    {
        uint64_t Bits = 0;
        Scalar Type = Scalar::Unset;
    };
    enum class ExecutionState : unsigned char
    {
        Empty,
        Ready,
        Running,
        Suspended,
        Completed,
        Failed
    };
    enum class ExecutionError : unsigned char
    {
        None,
        NotBound,
        InvalidInstruction,
        InvalidOperand,
        MissingStorage,
        ReadOnlyStorage,
        InvalidType,
        TypeMismatch,
        UninitializedRegister,
        MissingLabel,
        DuplicateLabel,
        LabelAsValue,
        InvalidEntry,
        MissingReturn,
        RecursiveExec,
        DivideByZero,
        ArithmeticOverflow,
        InvalidShift,
        SelectOutOfRange,
        NativeCall,
        MissingExecHandler,
        ExecHandler,
        InvalidArguments,
        OutOfMemory,
        Busy,
        HostException,
        UnsupportedInstruction,
        Trap
    };
    struct ExecutionDiagnostic
    {
        ExecutionError Error = ExecutionError::None;
        size_t Instruction = 0, Operand = 0;
        AssemblyProgram::Origin Source;
        CallDiagnostic Call;
    };
    using ResolveRuntimeStorage = bool (*)(void*, const char*, const TypeInfo*, RuntimeStorage&);
    using ExecuteRuntimeExec = bool (*)(void*, const char*);
    // A null receiver queries member shape at Bind. Real addresses are resolved
    // from the current graph argument at execution time, never cached per argument.
    using ResolveRuntimeMember = bool (*)(void*, void* receiver, const char* member, const TypeInfo*, RuntimeStorage&);
    // Sync yield is a no-op. Async uses a host hook when present; otherwise no-op.
    using YieldRuntime = bool (*)(void*, bool async);
    // Return true to pause the VM; false to continue after handling the breakpoint.
    // No hook means no attached VM debugger, so debugbreak acts as a no-op.
    using DebugBreakRuntime = bool (*)(void*, const ExecutionDiagnostic& location);
    class RuntimeTypeRegistry;
    struct InterpreterHost
    {
        RuntimeTypeRegistry* RuntimeTypes = nullptr;
        bool (*CopyValue)(void*, const TypeInfo&, void*, const void*) = nullptr;
        MemoryHeap* Memory = nullptr;    // Shared program heap; otherwise this VM owns its buffers.
        const Source* Symbols = nullptr; // Optional compiler type/symbol catalogue.
        void* Context = nullptr;
        void* NativeReceiver = nullptr;
        // Invocation-owned receiver handle. Its address can change between calls;
        // member operands follow its current value after a lifecycle operation.
        RuntimeStorage* Receiver = nullptr;
        ResolveRuntimeStorage Resolve = nullptr;
        ExecuteRuntimeExec Exec = nullptr;
        YieldRuntime Yield = nullptr;
        ExecuteAssemblyCall AssemblyExecutor = nullptr; // Default: target.Instance is Interpreter*.
        ResolveRuntimeMember ResolveMember = nullptr;
        // Opaque graph identity -> live owning count. Provider must not dereference freed payloads.
        bool (*GraphRefCount)(void*, uintptr_t, uint64_t&) = nullptr;
        bool (*GraphElementIdentity)(void*, const void* reference, uintptr_t&) = nullptr;
        bool (*GraphElementRetain)(void*, uintptr_t) = nullptr;
        bool (*GraphElementCommit)(void*, void* reference, uintptr_t) = nullptr;
        DebugBreakRuntime DebugBreak = nullptr;
        // Typed local initialization/lifetime is supplied by the owning module.
        bool (*InitializeLocal)(void*, const VariableDeclaration&, const TypeInfo&, RuntimeStorage&) = nullptr;
        void (*ReleaseLocal)(void*, const TypeInfo&, RuntimeStorage&) = nullptr;
    };

    // One linked interpreter per node instance. Bind performs name resolution and
    // allocation; execution does neither, except explicit new/free or host code.
    // Program/descriptors/host storage must outlive the interpreter. No recursion,
    // implicit instruction budget, Flax dependency, or automatic task dispatch.
    class VOID_SCRIPT_CORE_API Interpreter
    {
        struct Impl;
        Impl* _impl = nullptr;
        MemoryHeap _memory;

    public:
        Interpreter() = default;
        ~Interpreter();
        Interpreter(const Interpreter&) = delete;
        Interpreter& operator=(const Interpreter&) = delete;
        bool Bind(const AssemblyProgram&, const InterpreterHost&, const CallBindings*, ExecutionDiagnostic&);
        ExecutionState Begin(const char* entry = nullptr);
        ExecutionState Resume();
        // Non-exec parameters in declaration order. Values use instance-owned
        // storage; & parameters alias the supplied address. Outputs copy back on ret.
        ExecutionState Invoke(void* const* arguments, size_t count, const char* entry = nullptr);
        ExecutionState State() const;
        const ExecutionDiagnostic& Diagnostic() const;
        RegisterWord* Registers();                      // Exactly 100 words, owned by this instance.
        RuntimeStorage Storage(const char* name) const; // Link/debug access, not an instruction-time lookup.
        static Scalar ScalarType(const TypeInfo&);
        static size_t ScalarSize(Scalar);
        static const char* ErrorName(ExecutionError);
        static CallError ExecuteAssembly(void*, const AssemblyCallTarget&, void* const*, size_t);
    };
} // namespace VoidScriptRuntime

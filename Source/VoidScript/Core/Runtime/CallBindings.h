#pragma once
#include "../ASM/Program.h"
#include "VE_Reflect.h"

namespace VoidScriptRuntime
{
    enum class CallError : unsigned char
    {
        None,
        InvalidTarget,
        DuplicateTarget,
        UnsupportedNative,
        InvalidSignature,
        MissingEntry,
        NotCall,
        UnknownTarget,
        ArgumentCount,
        MissingReceiver,
        MissingStorage,
        StorageTooSmall,
        MisalignedStorage,
        ReadOnlyStorage,
        CannotDiscard,
        OutOfMemory,
        MissingAssemblyExecutor,
        Trapped
    };
    struct CallDiagnostic
    {
        CallError Error = CallError::None;
        size_t Operand = 0; // Zero-based argument, excluding the target.
        size_t Expected = 0, Actual = 0;
    };
    enum class Passing : unsigned char
    {
        Value,
        Reference,
        RValueReference,
        Result,
        ReferenceResult
    };
    struct CallParameter
    {
        const VE_Reflect::TypeRef* NativeType = nullptr; // Borrowed exact compiler type, if native.
        const TypeInfo* AssemblyType = nullptr;          // Borrowed VASM signature type, if available.
        size_t Size = 0, Alignment = 1;
        Passing Pass = Passing::Value;
        bool Writable = false;
        bool Discardable = false;
        const VariableDeclaration* SourceParameter = nullptr;
    };
    struct CallStorage
    {
        void* Address = nullptr;
        size_t Size = 0;
        bool ReadOnly = false;
    };
    // Resolves an operand to real typed storage, never to a boxed/converting value.
    // The host type-checks NativeType/Passing and supplies the expected native ABI.
    using ResolveCallStorage = bool (*)(void* context, const char* operand, const CallParameter&, CallStorage&);
    struct AssemblyCallTarget
    {
        const AssemblyProgram* Program = nullptr;
        static constexpr size_t DefaultEntry = static_cast<size_t>(-1);
        size_t Entry = DefaultEntry; // Named label index, or the default function entry.
        void* Instance = nullptr;    // Host-owned per-node-instance registers/state.
    };
    using ExecuteAssemblyCall = CallError (*)(void* context,
                                              const AssemblyCallTarget&,
                                              void* const* arguments,
                                              size_t count);

    // Linked call site. Resolution/validation/allocation happens only during Bind.
    // All native descriptors, storage, receiver and program must outlive this object.
    // One plan belongs to one instance; use separate plans for concurrent instances.
    class VOID_SCRIPT_CORE_API BoundCall
    {
        friend class CallBindings;
        const VE_Reflect::Function* _native = nullptr;
        AssemblyCallTarget _assembly;
        void* _receiver = nullptr;
        void** _arguments = nullptr;
        size_t _count = 0;
        bool _hasResult = false;
        bool _receiverArgument = false;
        bool _receiverObject = false;
        void* _discardAllocation = nullptr;
        void Swap(BoundCall&) noexcept;

    public:
        BoundCall() = default;
        ~BoundCall();
        BoundCall(const BoundCall&) = delete;
        BoundCall& operator=(const BoundCall&) = delete;
        BoundCall(BoundCall&&) noexcept;
        BoundCall& operator=(BoundCall&&) noexcept;
        const VE_Reflect::Function* NativeFunction() const
        {
            return _native;
        }
        bool IsBound() const
        {
            return _native || _assembly.Program;
        }
        // Hot path: no string lookup, allocation, conversions or per-operand checks.
        CallError Execute(ExecuteAssemblyCall assemblyExecutor = nullptr, void* context = nullptr) const;
        // Same linked signature, with addresses supplied by a VM activation. The
        // caller guarantees the already-validated ABI, lifetimes and argument count.
        // This permits raw reference parameters without relinking or boxing.
        CallError ExecuteWithArguments(void* const* arguments,
                                       void* receiver,
                                       ExecuteAssemblyCall assemblyExecutor = nullptr,
                                       void* context = nullptr) const;
    };

    class VOID_SCRIPT_CORE_API CallBindings
    {
        struct Entry;
        Entry* _entries = nullptr;

    public:
        CallBindings() = default;
        ~CallBindings();
        CallBindings(const CallBindings&) = delete;
        CallBindings& operator=(const CallBindings&) = delete;
        // Bind an explicit VM symbol to an exact native overload. No overload guessing.
        CallError AddNative(const char* symbol,
                            const VE_Reflect::Function&,
                            const NodeDeclaration* declaration = nullptr);
        // Parameters are in VASM call order, including output slots.
        CallError AddAssembly(const char* symbol,
                              const AssemblyProgram&,
                              const char* entry,
                              const CallParameter* parameters,
                              size_t count,
                              void* instance = nullptr,
                              const NodeDeclaration* declaration = nullptr);
        // Borrowed exact signature for the instruction resolver/validator.
        bool Describe(const char* symbol, const CallParameter*& parameters, size_t& count, bool& native) const;
        // Failed binding leaves 'output' untouched. Native return is the last operand.
        bool Bind(const AssemblyInstruction&,
                  ResolveCallStorage,
                  void* storageContext,
                  void* receiver,
                  BoundCall& output,
                  CallDiagnostic&) const;
    };
} // namespace VoidScriptRuntime

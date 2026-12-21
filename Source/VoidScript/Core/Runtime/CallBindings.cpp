#include "CallBindings.h"
#include "../Graph/Containers.h"
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

namespace VoidScriptRuntime
{
    namespace
    {
        bool ValidSymbol(const char* symbol)
        {
            if (!symbol || !*symbol || !strcmp(symbol, "_"))
                return false;
            if (symbol[0] == 'r' && symbol[1] >= '0' && symbol[1] <= '9')
            {
                const char* p = symbol + 1;
                while (*p >= '0' && *p <= '9')
                    ++p;
                if (!*p)
                    return false; // Register-held indirect calls are not VASM symbols.
            }
            return true;
        }
        bool PowerOfTwo(size_t size)
        {
            return size && !(size & (size - 1));
        }
        template <class T> void Exchange(T& a, T& b)
        {
            T temporary = a;
            a = b;
            b = temporary;
        }
        bool DescribeNativeType(const VE_Reflect::TypeRef& type, CallParameter& output)
        {
            using K = VE_Reflect::Kind;
            if (!type.Layers.Count || type.Size <= 0 || type.Alignment <= 0)
                return false;
            output.NativeType = &type;
            output.Size = static_cast<size_t>(type.Size);
            output.Alignment = static_cast<size_t>(type.Alignment);
            if (!PowerOfTwo(output.Alignment))
                return false;
            const K outer = type.Layers[0].Type;
            if (outer == K::LValueReference || outer == K::RValueReference)
            {
                if (type.Layers.Count < 2)
                    return false;
                output.Pass = outer == K::LValueReference ? Passing::Reference : Passing::RValueReference;
                output.Writable = !(type.Layers[1].Qualifiers & VE_Reflect::Const);
            }
            return true;
        }
    } // namespace
    struct CallBindings::Entry
    {
        Entry* Next = nullptr;
        char* Symbol = nullptr;
        const VE_Reflect::Function* Native = nullptr;
        const NodeDeclaration* Declaration = nullptr;
        AssemblyCallTarget Assembly;
        CallParameter* Parameters = nullptr;
        size_t Count = 0;
        bool HasResult = false;
        bool ReceiverArgument = false;
        bool ReceiverObject = false;
        ~Entry()
        {
            free(Symbol);
            free(Parameters);
        }
        void Destroy()
        {
            this->~Entry();
            free(this);
        }
    };
    BoundCall::~BoundCall()
    {
        free(_arguments);
        free(_discardAllocation);
    }
    void BoundCall::Swap(BoundCall& other) noexcept
    {
        Exchange(_native, other._native);
        Exchange(_assembly, other._assembly);
        Exchange(_receiver, other._receiver);
        Exchange(_arguments, other._arguments);
        Exchange(_count, other._count);
        Exchange(_hasResult, other._hasResult);
        Exchange(_receiverArgument, other._receiverArgument);
        Exchange(_receiverObject, other._receiverObject);
        Exchange(_discardAllocation, other._discardAllocation);
    }
    BoundCall::BoundCall(BoundCall&& other) noexcept
    {
        Swap(other);
    }
    BoundCall& BoundCall::operator=(BoundCall&& other) noexcept
    {
        if (this != &other)
        {
            BoundCall temporary;
            temporary.Swap(other);
            Swap(temporary);
        }
        return *this;
    }
    CallError BoundCall::Execute(ExecuteAssemblyCall executor, void* context) const
    {
        return ExecuteWithArguments(_arguments, _receiver, executor, context);
    }
    CallError BoundCall::ExecuteWithArguments(void* const* arguments,
                                              void* receiver,
                                              ExecuteAssemblyCall executor,
                                              void* context) const
    {
        if (_native)
        {
            if (_receiverArgument)
            {
                if (_receiverObject)
                    receiver = arguments[0];
                else
                    memcpy(&receiver, arguments[0], sizeof(receiver));
                if (!receiver)
                    return CallError::MissingReceiver;
                _native->Invoke(receiver, arguments + 1, _hasResult ? arguments[_count - 1] : nullptr);
            }
            else
                _native->Invoke(receiver, arguments, _hasResult ? arguments[_count - 1] : nullptr);
            return CallError::None;
        }
        if (_assembly.Program)
            return executor ? executor(context, _assembly, arguments, _count) : CallError::MissingAssemblyExecutor;
        return CallError::UnknownTarget;
    }
    CallBindings::~CallBindings()
    {
        while (_entries)
        {
            Entry* next = _entries->Next;
            _entries->Destroy();
            _entries = next;
        }
    }
    CallError CallBindings::AddNative(const char* symbol,
                                      const VE_Reflect::Function& function,
                                      const NodeDeclaration* declaration)
    {
        if (!ValidSymbol(symbol))
            return CallError::InvalidTarget;
        for (Entry* entry = _entries; entry; entry = entry->Next)
            if (!strcmp(entry->Symbol, symbol) &&
                (!entry->Declaration || !declaration || entry->Declaration == declaration))
                return CallError::DuplicateTarget;
        if (!function.Invoke)
            return CallError::UnsupportedNative;
        if (!function.Result.Layers.Count)
            return CallError::InvalidSignature;
        const bool result = function.Result.Layers[0].Type != VE_Reflect::Kind::Void;
        if (function.Parameters.Count > SIZE_MAX / sizeof(CallParameter) - 2)
            return CallError::OutOfMemory;
        void* memory = malloc(sizeof(Entry));
        Entry* entry = memory ? ::new (memory) Entry() : nullptr;
        if (entry)
            entry->Declaration = declaration;
        if (!entry)
            return CallError::OutOfMemory;
        size_t declaredCount = 0;
        if (declaration)
            for (size_t p = 0; p < declaration->Pins.Count(); ++p)
            {
                const auto* pin = declaration->GetPin(p);
                if (pin && !pin->DeclaredType.Name.Equals(AssemblyProgram::Text("exec")))
                    ++declaredCount;
            }
        entry->ReceiverArgument = declaration && function.Kind == VE_Reflect::FunctionKind::Method &&
                                  !(function.Flags & VE_Reflect::Static) &&
                                  declaredCount == function.Parameters.Count + (result ? 1 : 0) + 1;
        const size_t first = entry->ReceiverArgument ? 1 : 0;
        entry->Count = first + function.Parameters.Count + (result ? 1 : 0);
        entry->Symbol = static_cast<char*>(malloc(strlen(symbol) + 1));
        entry->Parameters =
            entry->Count ? static_cast<CallParameter*>(calloc(entry->Count, sizeof(CallParameter))) : nullptr;
        if (!entry->Symbol || (entry->Count && !entry->Parameters))
        {
            entry->Destroy();
            return CallError::OutOfMemory;
        }
        strcpy(entry->Symbol, symbol);
        for (size_t i = 0; i < entry->Count; ++i)
            ::new (entry->Parameters + i) CallParameter();
        if (first)
        {
            entry->Parameters[0].Size = sizeof(void*);
            entry->Parameters[0].Alignment = alignof(void*);
        }
        for (size_t i = 0; i < function.Parameters.Count; ++i)
            if (!DescribeNativeType(function.Parameters[i].Type, entry->Parameters[first + i]))
            {
                entry->Destroy();
                return CallError::InvalidSignature;
            }
        if (result)
        {
            auto& parameter = entry->Parameters[entry->Count - 1];
            parameter.NativeType = &function.Result;
            parameter.Size = function.ResultStorageSize;
            parameter.Alignment = function.ResultStorageAlignment;
            if (!parameter.Size || !PowerOfTwo(parameter.Alignment))
            {
                entry->Destroy();
                return CallError::InvalidSignature;
            }
            const auto kind = function.Result.Layers[0].Type;
            parameter.Pass = (kind == VE_Reflect::Kind::LValueReference || kind == VE_Reflect::Kind::RValueReference)
                                 ? Passing::ReferenceResult
                                 : Passing::Result;
            parameter.Writable = true;
            parameter.Discardable = true;
        }
        if (declaration)
        {
            size_t index = 0;
            for (size_t p = 0; p < declaration->Pins.Count(); ++p)
            {
                const auto* pin = declaration->GetPin(p);
                if (!pin || pin->DeclaredType.Name.Equals(AssemblyProgram::Text("exec")))
                    continue;
                if (index >= entry->Count)
                {
                    entry->Destroy();
                    return CallError::InvalidSignature;
                }
                if (index == 0 && entry->ReceiverArgument && pin->DeclaredType.NativeSymbol)
                {
                    entry->ReceiverObject = true;
                    auto& receiver = entry->Parameters[0];
                    receiver.Size = pin->DeclaredType.NativeSize;
                    receiver.Alignment = pin->DeclaredType.NativeAlignment;
                    receiver.Pass = Passing::Reference;
                    receiver.Writable = !(function.Flags & VE_Reflect::ConstMethod);
                    if (!receiver.Size || !PowerOfTwo(receiver.Alignment) || !pin->IsReference)
                    {
                        entry->Destroy();
                        return CallError::InvalidSignature;
                    }
                }
                entry->Parameters[index].AssemblyType = &pin->DeclaredType;
                entry->Parameters[index++].SourceParameter = pin;
            }
            if (index != entry->Count)
            {
                entry->Destroy();
                return CallError::InvalidSignature;
            }
        }
        entry->Native = &function;
        entry->HasResult = result;
        entry->Next = _entries;
        _entries = entry;
        return CallError::None;
    }
    CallError CallBindings::AddAssembly(const char* symbol,
                                        const AssemblyProgram& program,
                                        const char* label,
                                        const CallParameter* parameters,
                                        size_t count,
                                        void* instance,
                                        const NodeDeclaration* declaration)
    {
        if (!declaration)
            declaration = program.Declaration;
        if (!ValidSymbol(symbol))
            return CallError::InvalidTarget;
        for (Entry* entry = _entries; entry; entry = entry->Next)
            if (!strcmp(entry->Symbol, symbol) &&
                (!entry->Declaration || !declaration || entry->Declaration == declaration))
                return CallError::DuplicateTarget;
        if ((count && !parameters) || count > SIZE_MAX / sizeof(CallParameter))
            return CallError::InvalidSignature;
        size_t index = AssemblyCallTarget::DefaultEntry;
        const bool defaultEntry =
            (!label || !*label) && (program.Code.Count() || program.IsDeferred) &&
            (program.HasImplicitEntry || !program.Entries.Count());
        if (!defaultEntry)
        {
            if ((!label || !*label) && program.Entries.Count() == 1)
                label = program.Entries[0].CStr();
            if (label && *label)
                for (size_t i = 0; i < program.Code.Count(); ++i)
                    if (program.Code[i].Kind == AssemblyInstruction::Label && program.Code[i].Paramiters.Count() == 1 &&
                        !strcmp(program.Code[i].Paramiters[0].ParamiterText.CStr(), label))
                    {
                        if (index != AssemblyCallTarget::DefaultEntry)
                            return CallError::InvalidSignature;
                        index = i;
                    }
            if (index == AssemblyCallTarget::DefaultEntry)
                return CallError::MissingEntry;
        }
        for (size_t i = 0; i < count; ++i)
            if (!parameters[i].Size || !PowerOfTwo(parameters[i].Alignment) ||
                (parameters[i].Discardable && (!parameters[i].Writable || parameters[i].Pass != Passing::Result)))
                return CallError::InvalidSignature; // Only output-only values can use discard storage.
        void* memory = malloc(sizeof(Entry));
        Entry* entry = memory ? ::new (memory) Entry() : nullptr;
        if (entry)
            entry->Declaration = declaration;
        if (!entry)
            return CallError::OutOfMemory;
        entry->Symbol = static_cast<char*>(malloc(strlen(symbol) + 1));
        entry->Parameters = count ? static_cast<CallParameter*>(malloc(count * sizeof(CallParameter))) : nullptr;
        if (!entry->Symbol || (count && !entry->Parameters))
        {
            entry->Destroy();
            return CallError::OutOfMemory;
        }
        strcpy(entry->Symbol, symbol);
        for (size_t i = 0; i < count; ++i)
            ::new (entry->Parameters + i) CallParameter(parameters[i]);
        size_t typed = 0;
        for (const auto& parameter : program.Parameters)
            if (!parameter.Type.Name.Equals(AssemblyProgram::Text("exec")))
                ++typed;
        if (typed == count)
        {
            size_t i = 0;
            for (const auto& parameter : program.Parameters)
                if (!parameter.Type.Name.Equals(AssemblyProgram::Text("exec")))
                {
                    if (!entry->Parameters[i].AssemblyType)
                        entry->Parameters[i].AssemblyType = &parameter.Type;
                    ++i;
                }
        }
        entry->Count = count;
        entry->Assembly = {&program, index, instance};
        entry->Next = _entries;
        _entries = entry;
        return CallError::None;
    }
    bool CallBindings::Describe(const char* symbol, const CallParameter*& parameters, size_t& count, bool& native) const
    {
        const Entry* selected = nullptr;
        for (Entry* entry = _entries; entry; entry = entry->Next)
            if (symbol && !strcmp(entry->Symbol, symbol))
            {
                if (selected)
                {
                    parameters = nullptr;
                    count = 0;
                    native = false;
                    return false;
                }
                selected = entry;
            }
        parameters = selected ? selected->Parameters : nullptr;
        count = selected ? selected->Count : 0;
        native = selected && selected->Native;
        return selected != nullptr;
    }
    bool CallBindings::Bind(const AssemblyInstruction& instruction,
                            ResolveCallStorage resolve,
                            void* context,
                            void* receiver,
                            BoundCall& output,
                            CallDiagnostic& diagnostic) const
    {
        diagnostic = {};
        const auto fail = [&](CallError error, size_t operand = 0, size_t expected = 0, size_t actual = 0) -> bool
        {
            diagnostic.Error = error;
            diagnostic.Operand = operand;
            diagnostic.Expected = expected;
            diagnostic.Actual = actual;
            return false;
        };
        if (instruction.Kind != AssemblyInstruction::Call || !instruction.Paramiters.Count())
            return fail(CallError::NotCall);
        const char* symbol = instruction.Paramiters[0].ParamiterText.CStr();
        const Entry* entry = nullptr;
        const auto* declaration = instruction.Paramiters[0].CallableDeclaration;
        size_t matches = 0;
        for (const Entry* candidate = _entries; candidate; candidate = candidate->Next)
            if (!strcmp(candidate->Symbol, symbol))
            {
                if (declaration && candidate->Declaration == declaration)
                {
                    entry = candidate;
                    matches = 1;
                    break;
                }
                if (!declaration || !candidate->Declaration)
                {
                    entry = candidate;
                    ++matches;
                }
            }
        if (matches > 1)
            return fail(CallError::InvalidSignature);
        if (!entry)
            return fail(CallError::UnknownTarget);
        const size_t count = instruction.Paramiters.Count() - 1;
        if (count != entry->Count)
            return fail(CallError::ArgumentCount, 0, entry->Count, count);
        if (entry->Native && entry->Native->Kind != VE_Reflect::FunctionKind::Free &&
            entry->Native->Kind != VE_Reflect::FunctionKind::Constructor &&
            !(entry->Native->Flags & VE_Reflect::Static) && !entry->ReceiverArgument && !receiver)
            return fail(CallError::MissingReceiver);
        BoundCall linked;
        if (count > SIZE_MAX / sizeof(void*))
            return fail(CallError::OutOfMemory);
        linked._arguments = count ? static_cast<void**>(malloc(count * sizeof(void*))) : nullptr;
        if (count && !linked._arguments)
            return fail(CallError::OutOfMemory);
        size_t scratchSize = 0;
        for (size_t i = 0; i < count; ++i)
            if (!strcmp(instruction.Paramiters[i + 1].ParamiterText.CStr(), "_"))
            {
                const auto& parameter = entry->Parameters[i];
                if (!parameter.Discardable)
                    return fail(CallError::CannotDiscard, i);
                if (parameter.Size > SIZE_MAX - parameter.Alignment ||
                    scratchSize > SIZE_MAX - parameter.Size - parameter.Alignment + 1)
                    return fail(CallError::OutOfMemory, i);
                scratchSize += parameter.Size + parameter.Alignment - 1;
            }
        linked._discardAllocation = scratchSize ? malloc(scratchSize) : nullptr;
        if (scratchSize && !linked._discardAllocation)
            return fail(CallError::OutOfMemory);
        auto* scratch = static_cast<unsigned char*>(linked._discardAllocation);
        for (size_t i = 0; i < count; ++i)
        {
            const auto& parameter = entry->Parameters[i];
            const char* operand = instruction.Paramiters[i + 1].ParamiterText.CStr();
            CallStorage storage;
            if (!strcmp(operand, "_"))
            {
                const uintptr_t address = (reinterpret_cast<uintptr_t>(scratch) + parameter.Alignment - 1) &
                                          ~(static_cast<uintptr_t>(parameter.Alignment) - 1);
                storage = {reinterpret_cast<void*>(address), parameter.Size, false};
                scratch = reinterpret_cast<unsigned char*>(address) + parameter.Size;
            }
            else if (!resolve || !resolve(context, operand, parameter, storage) || !storage.Address)
                return fail(CallError::MissingStorage, i);
            if (storage.Size < parameter.Size)
                return fail(CallError::StorageTooSmall, i, parameter.Size, storage.Size);
            if (reinterpret_cast<uintptr_t>(storage.Address) % parameter.Alignment)
                return fail(CallError::MisalignedStorage, i, parameter.Alignment);
            if (parameter.Writable && storage.ReadOnly)
                return fail(CallError::ReadOnlyStorage, i);
            linked._arguments[i] = storage.Address;
        }
        linked._count = count;
        linked._native = entry->Native;
        linked._assembly = entry->Assembly;
        linked._receiverObject = entry->ReceiverObject;
        linked._receiverArgument = entry->ReceiverArgument;
        linked._hasResult = entry->HasResult;
        linked._receiver = receiver;
        output.Swap(linked);
        return true;
    }
} // namespace VoidScriptRuntime

#include "Internal/InterpreterState.h"
namespace VoidScriptRuntime
{
    auto Interpreter::Impl::ArrayArgument(Operand& arg, const CallParameter& expected, RuntimeStorage& storage) -> bool
    {
        if (arg.Kind != OperandKind::Cell || !expected.AssemblyType || !expected.AssemblyType->Format)
            return true;
        const auto& actual = Cells[arg.Index].ValueType;
        const auto& format = *expected.AssemblyType->Format;
        if (actual.Format || !actual.IsArray() || format.Nodes[format.Root].Form != TypeFormat::Kind::Array)
            return true;
        if (expected.Writable)
            return false; // A borrowed descriptor cannot replace inline storage.
        MemoryRange range;
        Text spelling = actual.Name;
        spelling.Append(actual.ArrayShape);
        if (!MemoryRange::Parse(spelling, range) || range.ExplicitStart || range.End.IsRegister ||
            range.End.Value > SIZE_MAX)
            return false;
        TypeInfo element = actual;
        element.ArrayShape.Clear();
        MemoryLayout::Info layout;
        if (!MemoryLayout::Get(element, Host.Symbols, Program->Declaration, layout) || !layout.Size ||
            range.End.Value > SIZE_MAX / layout.Size || storage.Size < size_t(range.End.Value) * layout.Size)
            return false;
        arg.CallArrayView = {storage.Address, size_t(range.End.Value)};
        storage = {&arg.CallArrayView, sizeof(FormatArrayData), Scalar::Opaque, true};
        return true;
    }

    auto Interpreter::Impl::ResolveCall(void* context, const char*, const CallParameter& expected, CallStorage& out)
        -> bool
    {
        auto& self = *static_cast<Impl*>(context);
        auto& op = self.Code[self.LinkingCall];
        const size_t n = self.LinkingArgument++;
        if (n + 1 >= op.Count)
            return false;
        auto& arg = op.Args[n + 1];
        op.Signature[n] = expected;
        if (arg.Kind == OperandKind::Discard && !expected.Discardable)
            return false;
        if (expected.Pass == Passing::ReferenceResult && arg.Kind == OperandKind::Cell)
        {
            out = {&arg.Constant.Bits, sizeof(uintptr_t), false};
            return true;
        }
        const Scalar expectedType = NativeScalar(expected);
        if (expectedType != Scalar::Unset)
            arg.Hint = expectedType;
        if (arg.Kind == OperandKind::Discard && (expected.Size > 8 || expected.Alignment > alignof(uint64_t)))
        {
            if (!expected.Alignment || expected.Alignment & (expected.Alignment - 1) ||
                expected.Size > SIZE_MAX - expected.Alignment)
                return false;
            arg.Allocation = calloc(1, expected.Size + expected.Alignment - 1);
            if (!arg.Allocation)
                return false;
            arg.Bytes = reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(arg.Allocation) + expected.Alignment - 1) &
                                                ~(uintptr_t(expected.Alignment) - 1));
            arg.Size = expected.Size;
        }
        RuntimeStorage storage;
        if (arg.Kind == OperandKind::Address)
            storage = {&arg.Constant.Bits, sizeof(uintptr_t), Scalar::Pointer, true};
        else if (arg.Kind == OperandKind::Indirect ||
            (arg.Kind == OperandKind::Cell && self.Cells[arg.Index].Receiver != None))
        {
            // Bind validates shape; dynamic indices/receivers only exist at execution.
            if (!expected.Alignment || expected.Size > SIZE_MAX - expected.Alignment)
                return false;
            if (!arg.Allocation)
            {
                arg.Allocation = calloc(1, expected.Size + expected.Alignment - 1);
                if (!arg.Allocation)
                    return false;
                arg.Bytes =
                    reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(arg.Allocation) + expected.Alignment - 1) &
                                            ~(uintptr_t(expected.Alignment) - 1));
            }
            storage = arg.Kind == OperandKind::Indirect ? RuntimeStorage{arg.Bytes,
                                                                         arg.GraphView ? sizeof(uintptr_t) : arg.Size,
                                                                         arg.GraphView ? Scalar::Pointer : arg.Hint,
                                                                         false}
                                                        : self.Cells[arg.Index].Storage;
            storage.Address = arg.Bytes;
        }
        else
            storage = self.Storage(arg);
        if (arg.Kind == OperandKind::Literal && !arg.Bytes && expectedType != Scalar::Unset)
        {
            const auto actual = arg.Constant.Type;
            if (actual != expectedType &&
                !(actual == Scalar::I32 && expectedType == Scalar::Boolean && arg.Constant.Bits <= 1))
                return false;
            storage = self.Storage(arg); // Literals cannot be native outputs.
        }
        if (expectedType != Scalar::Unset && storage.Type != Scalar::Unset && storage.Type != expectedType &&
            !(arg.Kind == OperandKind::Reg) && !(storage.Type == Scalar::I32 && expectedType == Scalar::Boolean))
            return false;
        if (!self.ArrayArgument(arg, expected, storage))
            return false;
        out = {storage.Address, storage.Size, storage.ReadOnly};
        return out.Address != nullptr;
    }

    auto Interpreter::Impl::ValueType(Scalar type) -> TypeInfo
    {
        const char* name = nullptr;
        switch (type)
        {
        case Scalar::I8:
            name = "byte";
            break;
        case Scalar::U8:
            name = "ubyte";
            break;
        case Scalar::I16:
            name = "short";
            break;
        case Scalar::U16:
            name = "ushort";
            break;
        case Scalar::I32:
            name = "int";
            break;
        case Scalar::U32:
            name = "uint";
            break;
        case Scalar::I64:
            name = "long";
            break;
        case Scalar::U64:
            name = "ulong";
            break;
        case Scalar::F16:
            name = "half";
            break;
        case Scalar::F32:
            name = "float";
            break;
        case Scalar::F64:
            name = "double";
            break;
        case Scalar::Pointer:
            name = "pointer";
            break;
        case Scalar::Boolean:
            name = "bool";
            break;
        default:
            break;
        }
        return TypeInfo::FromName(name ? name : "");
    }

    auto Interpreter::Impl::Call(Op& op) -> bool
    {
        for (size_t p = 1; p < op.Count; ++p)
        {
            auto& operand = op.Args[p];
            const auto& signature = op.Signature[p - 1];
            RuntimeStorage storage = signature.Pass == Passing::ReferenceResult && operand.Kind == OperandKind::Cell
                ? RuntimeStorage{&operand.Constant.Bits, sizeof(uintptr_t), Scalar::Pointer, false}
                : Storage(operand);
            if (!ArrayArgument(operand, signature, storage))
                return Fail(ExecutionError::InvalidArguments, p);
            if (!storage.Address || storage.Size < signature.Size ||
                reinterpret_cast<uintptr_t>(storage.Address) % signature.Alignment)
                return Fail(ExecutionError::InvalidArguments, p);
            const Scalar type = NativeScalar(signature);
            if (operand.Kind == OperandKind::Reg && signature.Pass != Passing::Result &&
                signature.Pass != Passing::ReferenceResult)
            {
                const auto& reg = Regs[operand.Index];
                if (reg.Type == Scalar::Unset)
                    return Fail(ExecutionError::UninitializedRegister, p);
                if (type != Scalar::Unset && reg.Type != type &&
                    !(type == Scalar::Boolean && !Floating(reg.Type) && reg.Bits <= 1))
                    return Fail(ExecutionError::TypeMismatch, p);
            }
            op.Addresses[p - 1] = storage.Address;
            operand.GraphViewOwner = false;
            operand.GraphViewWritable = signature.Writable;
            if (operand.Kind == OperandKind::Indirect && operand.GraphView)
            {
                operand.GraphViewOwner = true;
                for (size_t previous = 1; previous < p; ++previous)
                {
                    auto& other = op.Args[previous];
                    if (other.Kind != OperandKind::Indirect || !other.GraphViewOwner ||
                        other.IndirectAddress != operand.IndirectAddress)
                        continue;
                    operand.GraphViewOwner = false;
                    other.GraphViewWritable = other.GraphViewWritable || signature.Writable;
                    op.Addresses[p - 1] = op.Addresses[previous - 1];
                    break;
                }
            }
        }
        for (size_t p = 1; p < op.Count; ++p)
            if (op.Args[p].GraphViewOwner)
            {
                if (Host.GraphElementRetain && Host.GraphElementRetain(Host.Context, op.Args[p].GraphIdentity))
                    continue;
                for (size_t previous = 1; previous < p; ++previous)
                    if (op.Args[previous].GraphViewOwner && Host.GraphElementCommit)
                        Host.GraphElementCommit(Host.Context, nullptr, op.Args[previous].GraphIdentity);
                return Fail(ExecutionError::InvalidArguments, p);
            }
        const auto executor = Host.AssemblyExecutor ? Host.AssemblyExecutor : Interpreter::ExecuteAssembly;
        Cell* constructed = nullptr;
        const auto* native = op.Call.NativeFunction();
        if (native && native->Result.Layers.Count && native->Result.Layers[0].Type == VE_Reflect::Kind::Record && op.Count > 1 &&
            op.Args[op.Count - 1].Kind == OperandKind::Cell)
        {
            auto& cell = Cells[op.Args[op.Count - 1].Index];
            if (cell.NativeDestroy)
            {
                constructed = &cell;
                if (cell.NativeLive)
                {
                    cell.NativeLive = false;
                    cell.NativeDestroy(cell.Storage.Address, nullptr, nullptr);
                }
            }
        }
        const CallError error = op.Call.ExecuteWithArguments(
            op.Addresses, Host.NativeReceiver, executor, Host.AssemblyExecutor ? Host.Context : this);
        for (size_t p = 1; p < op.Count; ++p)
        {
            auto& operand = op.Args[p];
            if (!operand.GraphViewOwner)
                continue;
            void* destination =
                error == CallError::None && Status != ExecutionState::Failed && operand.GraphViewWritable
                    ? operand.IndirectAddress
                    : nullptr;
            if (!Host.GraphElementCommit || !Host.GraphElementCommit(Host.Context, destination, operand.GraphIdentity))
                return Fail(ExecutionError::InvalidArguments, p);
        }
        if (constructed && error == CallError::None)
            constructed->NativeLive = true;
        if (error == CallError::Trapped)
        {
            if (Status != ExecutionState::Failed)
                Fail(ExecutionError::Trap);
            return false;
        }
        if (Status == ExecutionState::Failed)
            return false;
        if (op.Waiting)
        {
            Status = ExecutionState::Suspended;
            return true;
        }
        if (error != CallError::None)
        {
            Error.Call.Error = error;
            return Fail(ExecutionError::NativeCall);
        }
        for (size_t p = 1; p < op.Count; ++p)
        {
            auto& arg = op.Args[p];
            const auto& signature = op.Signature[p - 1];
            if (signature.Pass == Passing::ReferenceResult && arg.Kind == OperandKind::Cell)
            {
                if (!arg.Constant.Bits)
                    return Fail(ExecutionError::InvalidArguments, p);
                auto& cell = Cells[arg.Index];
                cell.Storage.Address = reinterpret_cast<void*>(static_cast<uintptr_t>(arg.Constant.Bits));
                cell.NativeLive = false;
            }
            if (arg.Kind == OperandKind::Reg && signature.Writable)
            {
                const auto type = NativeScalar(signature);
                if (type == Scalar::Boolean)
                    Regs[arg.Index] = {uint64_t((Regs[arg.Index].Bits & 255) != 0), Scalar::I32};
                else if (type != Scalar::Unset)
                    Regs[arg.Index].Type = type;
            }
        }
        ++PC;
        return true;
    }

} // namespace VoidScriptRuntime

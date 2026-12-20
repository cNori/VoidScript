#include "Internal/InterpreterState.h"
namespace VoidScriptRuntime
{
    auto Interpreter::Impl::Storage(Operand& p) -> RuntimeStorage
    {
        if (p.Kind == OperandKind::Indirect)
        {
            const auto& address = Regs[p.Range.End.Register];
            if (address.Type != Scalar::Pointer)
                return {};
            auto* pointer = reinterpret_cast<void*>(static_cast<uintptr_t>(address.Bits));
            if (!pointer || uintptr_t(pointer) > UINTPTR_MAX - p.Size || !Host.Memory->Check(pointer, 0, p.Size) ||
                uintptr_t(pointer) % p.Alignment)
                return {};
            p.IndirectAddress = pointer;
            if (p.GraphView)
            {
                if (!Host.GraphElementIdentity || !Host.GraphElementIdentity(Host.Context, pointer, p.GraphIdentity))
                    return {};
                return {&p.GraphIdentity, sizeof(uintptr_t), Scalar::Pointer, false};
            }
            return {pointer, p.Size, p.Hint, false};
        }
        if (p.Kind == OperandKind::Reg)
            return {&Regs[p.Index].Bits, 8, Regs[p.Index].Type, false};
        if (p.Kind == OperandKind::Cell)
        {
            auto& cell = Cells[p.Index];
            if (cell.Receiver != None)
            {
                Operand parent;
                parent.Kind = OperandKind::Cell;
                parent.Index = cell.Receiver;
                const auto receiver = Storage(parent);
                if (cell.IsArrayElement)
                {
                    RuntimeStorage arrayStorage = receiver;
                    if (!cell.GraphArrayField.IsEmpty())
                    {
                        uintptr_t identity = 0;
                        if (!receiver.Address || receiver.Size != sizeof(GraphLifetime::Reference) ||
                            !Host.ResolveMember)
                            return {};
                        identity = static_cast<const GraphLifetime::Reference*>(receiver.Address)->Identity();
                        RuntimeStorage pointerStorage, countStorage;
                        TypeInfo pointerType = TypeInfo::FromName("pointer"), countType = TypeInfo::FromName("ulong");
                        if (!identity ||
                            !Host.ResolveMember(Host.Context,
                                                reinterpret_cast<void*>(identity),
                                                cell.GraphArrayField.CStr(),
                                                &pointerType,
                                                pointerStorage) ||
                            !Host.ResolveMember(Host.Context,
                                                reinterpret_cast<void*>(identity),
                                                cell.GraphArrayCountField.CStr(),
                                                &countType,
                                                countStorage))
                            return {};
                        if (!pointerStorage.Address || !countStorage.Address)
                            return {};
                        memcpy(&cell.GraphArrayView.Data, pointerStorage.Address, sizeof(void*));
                        uint64_t count = 0;
                        memcpy(&count, countStorage.Address, sizeof(count));
                        if (count > SIZE_MAX)
                            return {};
                        cell.GraphArrayView.Count = size_t(count);
                        arrayStorage = {
                            &cell.GraphArrayView, sizeof(FormatArrayData), Scalar::Opaque, receiver.ReadOnly};
                    }
                    if (!arrayStorage.Address)
                        return {};
                    RegisterWord index;
                    if (!Read(cell.ElementIndex, index))
                        return {};
                    void* data = arrayStorage.Address;
                    size_t count = arrayStorage.Size / cell.Storage.Size;
                    if (!cell.InlineArray)
                    {
                        if (arrayStorage.Size != sizeof(FormatArrayData))
                            return {};
                        const auto& array = *static_cast<const FormatArrayData*>(arrayStorage.Address);
                        data = array.Data;
                        count = array.Count;
                    }
                    if (index.Bits >= count || !data)
                        return {};
                    auto result = cell.Storage;
                    result.Address = static_cast<char*>(data) + size_t(index.Bits) * result.Size;
                    result.ReadOnly = result.ReadOnly || receiver.ReadOnly;
                    return result;
                }
                if (cell.IsSourceMember)
                {
                    RuntimeStorage backing = receiver;
                    if (!cell.GraphArrayField.IsEmpty())
                    {
                        uintptr_t identity = 0;
                        if (!receiver.Address || receiver.Size != sizeof(GraphLifetime::Reference) ||
                            !Host.ResolveMember)
                            return {};
                        identity = static_cast<const GraphLifetime::Reference*>(receiver.Address)->Identity();
                        if (!identity || !Host.ResolveMember(Host.Context,
                                                             reinterpret_cast<void*>(identity),
                                                             cell.GraphArrayField.CStr(),
                                                             &cell.GraphArrayType,
                                                             backing))
                            return {};
                    }
                    if (!backing.Address || cell.MemberOffset > backing.Size ||
                        cell.Storage.Size > backing.Size - cell.MemberOffset)
                        return {};
                    auto member = cell.Storage;
                    member.Address = static_cast<unsigned char*>(backing.Address) + cell.MemberOffset;
                    member.ReadOnly = member.ReadOnly || receiver.ReadOnly;
                    return member;
                }
                if (cell.IsValidity)
                {
                    if (cell.IsWildcardValidity)
                    {
                        if (!receiver.Address || receiver.Size != sizeof(WildcardValue))
                            return {};
                        cell.Validity = static_cast<const WildcardValue*>(receiver.Address)->IsValid();
                    }
                    else
                    {
                        uintptr_t identity = 0;
                        uint64_t count = 0;
                        if (!receiver.Address || receiver.Size != sizeof(GraphLifetime::Reference) ||
                            !Host.GraphRefCount)
                            return {};
                        identity = static_cast<const GraphLifetime::Reference*>(receiver.Address)->Identity();
                        if (!Host.GraphRefCount(Host.Context, identity, count))
                            return {};
                        cell.Validity = count > 0;
                    }
                    return {&cell.Validity, sizeof(bool), Scalar::Boolean, true};
                }
                void* object = nullptr;
                if (!receiver.Address || receiver.Size != sizeof(GraphLifetime::Reference))
                    return {};
                object =
                    reinterpret_cast<void*>(static_cast<const GraphLifetime::Reference*>(receiver.Address)->Identity());
                RuntimeStorage member;
                if (cell.IsGraphRefCount)
                {
                    if (!Host.GraphRefCount ||
                        !Host.GraphRefCount(Host.Context, reinterpret_cast<uintptr_t>(object), cell.GraphCount))
                        return {};
                    return {&cell.GraphCount, sizeof(uint64_t), Scalar::U64, true};
                }
                if (!object || !Host.ResolveMember ||
                    !Host.ResolveMember(Host.Context, object, cell.Member.CStr(), &cell.MemberType, member))
                    return {};
                if (member.Type != cell.Storage.Type || member.Size < cell.Storage.Size)
                    return {};
                member.ReadOnly = member.ReadOnly || cell.Storage.ReadOnly;
                return member;
            }
            return cell.Storage;
        }
        if (p.Kind == OperandKind::Literal)
            return {p.Bytes ? p.Bytes : &p.Constant.Bits,
                    p.Size ? p.Size : Interpreter::ScalarSize(p.Constant.Type),
                    p.Bytes ? Scalar::Opaque : p.Constant.Type,
                    true};
        if (p.Kind == OperandKind::Discard)
            return {p.Bytes ? p.Bytes : &p.Constant.Bits, p.Bytes ? p.Size : 8, p.Hint, false};
        return {};
    }

    auto Interpreter::Impl::Payload(Operand& p) -> RuntimeStorage
    {
        auto value = Storage(p);
        if (p.Kind == OperandKind::Reg)
            value.Size = Interpreter::ScalarSize(value.Type);
        return value;
    }

    auto Interpreter::Impl::Read(Operand& p, RegisterWord& value) -> bool
    {
        if (p.Kind == OperandKind::Reg)
        {
            value = Regs[p.Index];
            if (value.Type == Scalar::Unset)
                return Fail(ExecutionError::UninitializedRegister);
            if (value.Type == Scalar::Boolean)
                value = {uint64_t((value.Bits & 255) != 0), Scalar::I32};
            return true;
        }
        if (p.Kind == OperandKind::Address)
        {
            Operand base;
            base.Kind = OperandKind::Cell;
            base.Index = p.Index;
            const auto storage = Storage(base);
            if (!storage.Address)
                return Fail(ExecutionError::MissingStorage);
            value = {uint64_t(reinterpret_cast<uintptr_t>(storage.Address)), Scalar::Pointer};
            return true;
        }
        if (p.Kind == OperandKind::Literal && !p.Bytes)
        {
            value = p.Constant;
            return true;
        }
        const RuntimeStorage s = Storage(p);
        const size_t size = Interpreter::ScalarSize(s.Type);
        if (!size || !s.Address || s.Size < size)
            return Fail(ExecutionError::InvalidType);
        value = {0, s.Type};
        memcpy(&value.Bits, s.Address, size);
        if (s.Type == Scalar::Boolean)
            value = {uint64_t(value.Bits != 0), Scalar::I32};
        return true;
    }

    auto Interpreter::Impl::Write(Operand& p, const RegisterWord& value) -> bool
    {
        if (p.Kind == OperandKind::Reg)
        {
            Regs[p.Index] = value;
            Regs[p.Index].Bits &= Mask(value.Type);
            return true;
        }
        if (p.Kind == OperandKind::Discard)
            return true;
        RuntimeStorage s = Storage(p);
        if (s.ReadOnly)
            return Fail(ExecutionError::ReadOnlyStorage);
        const size_t size = Interpreter::ScalarSize(s.Type);
        if (!s.Address || !size || s.Size < size)
            return Fail(ExecutionError::InvalidType);
        if ((s.Type == Scalar::Pointer) != (value.Type == Scalar::Pointer))
            return Fail(ExecutionError::TypeMismatch);
        const bool compatible =
            s.Type == value.Type || (s.Type != Scalar::Pointer && value.Type != Scalar::Pointer && !Floating(s.Type) &&
                                     !Floating(value.Type) && size == Interpreter::ScalarSize(value.Type));
        if (!compatible && s.Type != Scalar::Boolean)
            return Fail(ExecutionError::TypeMismatch);
        if (s.Type == Scalar::Boolean)
        {
            const unsigned char b = Truth(value) ? 1 : 0;
            memcpy(s.Address, &b, 1);
        }
        else
            memcpy(s.Address, &value.Bits, size);
        return true;
    }

    auto Interpreter::Impl::BoundValue(const MemoryRange::Bound& bound, uint64_t& value) -> bool
    {
        if (!bound.IsRegister)
        {
            value = bound.Value;
            return true;
        }
        const auto& word = Regs[bound.Register];
        if (word.Type == Scalar::Unset || word.Type == Scalar::Pointer || word.Type == Scalar::Opaque ||
            Floating(word.Type))
            return Fail(ExecutionError::InvalidType);
        if (Signed(word.Type) && Integer(word) < 0)
            return Fail(ExecutionError::InvalidOperand);
        value = word.Bits & Mask(word.Type);
        return true;
    }

    auto Interpreter::Impl::Extent(Operand& range, size_t& offset, size_t& bytes) -> bool
    {
        uint64_t start = 0, end = 0;
        if (!BoundValue(range.Range.Start, start) || !BoundValue(range.Range.End, end))
            return false;
        if (end < start || !range.Size || end > SIZE_MAX / range.Size)
            return Fail(ExecutionError::ArithmeticOverflow);
        offset = static_cast<size_t>(start) * range.Size;
        bytes = static_cast<size_t>(end - start) * range.Size;
        return true;
    }

    auto Interpreter::Impl::Span(Operand& base, Operand& range, void*& pointer, size_t& bytes) -> bool
    {
        RegisterWord address;
        if (!Read(base, address))
            return false;
        if (address.Type != Scalar::Pointer)
            return Fail(ExecutionError::TypeMismatch);
        size_t offset = 0;
        if (!Extent(range, offset, bytes))
            return false;
        if (address.Bits > UINTPTR_MAX - offset || address.Bits + offset > UINTPTR_MAX - bytes)
            return Fail(ExecutionError::ArithmeticOverflow);
        if (bytes && !address.Bits)
            return Fail(ExecutionError::InvalidOperand);
        void* origin = reinterpret_cast<void*>(static_cast<uintptr_t>(address.Bits));
        if (!Host.Memory->Check(origin, offset, bytes))
            return Fail(ExecutionError::InvalidOperand);
        pointer = reinterpret_cast<void*>(static_cast<uintptr_t>(address.Bits) + offset);
        return true;
    }

    auto Interpreter::Impl::Cast(Op& op) -> bool
    {
        auto& source = op.Args[0];
        auto& target = op.Args[1];
        if (source.Range.ExplicitStart || target.Range.ExplicitStart || !source.Range.End.IsRegister ||
            !target.Range.End.IsRegister)
            return Fail(ExecutionError::InvalidOperand);
        const auto& from = Regs[source.Range.End.Register];
        const auto& to = Regs[target.Range.End.Register];
        if (from.Type != Scalar::Pointer || to.Type != Scalar::Pointer)
            return Fail(ExecutionError::TypeMismatch);
        void* input = reinterpret_cast<void*>(static_cast<uintptr_t>(from.Bits));
        void* output = reinterpret_cast<void*>(static_cast<uintptr_t>(to.Bits));
        if (!input || !output || !Host.Memory->Check(input, 0, source.Size) ||
            !Host.Memory->Check(output, 0, target.Size))
            return Fail(ExecutionError::InvalidOperand);
        if (op.Kind == I::ReinterpretCast)
        {
            if (source.Size != target.Size)
                return Fail(ExecutionError::TypeMismatch);
            memcpy(output, input, source.Size);
            return true;
        }
        if (source.Hint == Scalar::Opaque || target.Hint == Scalar::Opaque)
        {
            if (!source.Range.TypeName.Equals(target.Range.TypeName) || source.Size != target.Size)
                return Fail(ExecutionError::UnsupportedInstruction);
            memcpy(output, input, source.Size);
            return true;
        }
        RegisterWord value = {0, source.Hint};
        memcpy(&value.Bits, input, source.Size);
        const Scalar type = target.Hint;
        const size_t size = target.Size;
        if ((type == Scalar::Pointer || value.Type == Scalar::Pointer) && type != value.Type)
            return Fail(ExecutionError::TypeMismatch);
        RegisterWord result;
        result.Type = type;
        if (type == Scalar::Boolean)
            result.Bits = Truth(value) ? 1 : 0;
        else if (Floating(type))
            result = Real(Number(value), type);
        else if (Floating(value.Type))
        {
            const double n = trunc(Number(value)), limit = ldexp(1.0, int(size * 8 - (Signed(type) ? 1 : 0)));
            if (!isfinite(n) || n < (Signed(type) ? -limit : 0) || n >= limit)
                return Fail(ExecutionError::ArithmeticOverflow);
            result.Bits = Signed(type) ? uint64_t(static_cast<int64_t>(n)) : static_cast<uint64_t>(n);
        }
        else
            result.Bits = Signed(value.Type) ? uint64_t(Integer(value)) : value.Bits;
        result.Bits &= Mask(type);
        memcpy(output, &result.Bits, size);
        return true;
    }

} // namespace VoidScriptRuntime

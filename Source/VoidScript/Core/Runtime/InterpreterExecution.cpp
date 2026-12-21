#include "Internal/InterpreterState.h"
#include "ScalarArithmetic.h"
namespace VoidScriptRuntime
{
    auto Interpreter::Impl::Fail(ExecutionError error, size_t operand) -> bool
    {
        Error.Error = error;
        Error.Instruction = PC;
        Error.Operand = operand;
        if (Program && PC < Program->Origins.Count())
            Error.Source = Program->Origins[PC];
        Status = ExecutionState::Failed;
        return false;
    }

    auto Interpreter::Impl::Finish() -> bool
    {
        if (Invoked)
            for (size_t i = 0; i < ParameterCount; ++i)
            {
                auto& cell = Cells[Parameters[i]];
                if (cell.Output && !cell.Reference && cell.Argument)
                {
                    if (cell.CompositeCopy.Data())
                    {
                        Text error;
                        if (!cell.CompositeCopy.CopyTo(cell.Argument, error))
                            return Fail(ExecutionError::OutOfMemory);
                    }
                    else
                        memcpy(cell.Argument, cell.Storage.Address, cell.Storage.Size);
                }
            }
        Invoked = false;
        Status = ExecutionState::Completed;
        return true;
    }

    auto Interpreter::Impl::Transfer(Operand& target, size_t targetOperand, bool inlineBody) -> bool
    {
        if (target.Kind == OperandKind::Exec)
        {
            if (!Host.Exec ||
                !Host.Exec(Host.Context, Program->Code[PC].Paramiters[targetOperand].ParamiterText.CStr()))
                return Fail(ExecutionError::ExecHandler, targetOperand);
            if (inlineBody)
                ++PC;
            else
                Finish(); // A jump never resumes the instruction after itself.
            return true;
        }
        if (inlineBody)
            return Fail(ExecutionError::InvalidInstruction, targetOperand);
        PC = target.Index;
        return true;
    }

    auto Interpreter::Impl::Arithmetic(Op& op) -> bool
    {
        if (op.Kind == I::Nearest)
            return Fail(ExecutionError::UnsupportedInstruction);
        RegisterWord a, b;
        if (!Read(op.Args[1], a))
            return false;
        const bool unary = op.Count == 2;
        if (!unary && !Read(op.Args[2], b))
            return false;
        RegisterWord result;
        size_t operand=0;
        const auto error=EvaluateScalar(op.Kind,a,b,unary,result,operand);
        return error==ExecutionError::None ? Write(op.Args[0],result) : Fail(error,operand);
    }

    auto Interpreter::Impl::Run() -> ExecutionState
    {
        if (Active)
        {
            Fail(ExecutionError::RecursiveExec);
            return Status;
        }
        Active = true;
        Status = ExecutionState::Running;
        try
        {
            while (PC < Count && Status == ExecutionState::Running)
            {
                auto& op = Code[PC];
                RegisterWord value;
                switch (op.Kind)
                {
                case I::Label:
                    ++PC;
                    break;
                case I::Trap:
                    Fail(ExecutionError::Trap);
                    break;
                case I::DebugBreak:
                {
                    ExecutionDiagnostic location;
                    location.Instruction = PC;
                    if (PC < Program->Origins.Count())
                        location.Source = Program->Origins[PC];
                    ++PC;
                    if (Host.DebugBreak && Host.DebugBreak(Host.Context, location))
                    {
                        Error = location;
                        Status = ExecutionState::Suspended;
                    }
                    break;
                }
                case I::Move:
                    if (Read(op.Args[1], value) && Write(op.Args[0], value))
                        ++PC;
                    break;
                case I::Load:
                    if ((op.Args[1].Kind == OperandKind::Cell || op.Args[1].Kind == OperandKind::Indirect) &&
                        Storage(op.Args[1]).Type == Scalar::Opaque)
                    {
                        const auto storage = Storage(op.Args[1]);
                        if (!storage.Address)
                        {
                            Fail(ExecutionError::MissingStorage);
                            break;
                        }
                        value = {uint64_t(reinterpret_cast<uintptr_t>(storage.Address)), Scalar::Pointer};
                        if (Write(op.Args[0], value))
                            ++PC;
                    }
                    else if (Read(op.Args[1], value) && Write(op.Args[0], value))
                        ++PC;
                    break;
                case I::Store:
                    if (Read(op.Args[0], value) && Write(op.Args[1], value))
                        ++PC;
                    break;
                case I::Return:
                    Finish();
                    break;
                case I::Jump:
                    if (op.Count == 2)
                    {
                        if (!Read(op.Args[0], value))
                            break;
                        if (!Truth(value))
                        {
                            ++PC;
                            break;
                        }
                    }
                    Transfer(op.Args[op.Count - 1], op.Count - 1, false);
                    break;
                case I::Link:
                    Transfer(op.Args[0], 0, true);
                    break;
                case I::Yield:
                    ++PC;
                    if (Program->IsAsync && Host.Yield)
                    {
                        if (Host.Yield(Host.Context, true))
                            Status = ExecutionState::Suspended;
                    }
                    else
                        SyncNoOp();
                    break;
                case I::Call:
                    Call(op);
                    break;
                case I::Select:
                {
                    if (!Read(op.Args[0], value))
                        break;
                    if (Floating(value.Type) || (Signed(value.Type) && Integer(value) < 0))
                    {
                        Fail(ExecutionError::SelectOutOfRange);
                        break;
                    }
                    const uint64_t index = value.Bits & Mask(value.Type);
                    if (op.Count == 3 && (op.Args[2].Bytes || Storage(op.Args[2]).Type == Scalar::Opaque))
                    {
                        auto storage = Storage(op.Args[2]);
                        const Scalar type = op.Args[2].Hint;
                        const size_t size = Interpreter::ScalarSize(type);
                        if (!size || index >= storage.Size / size)
                        {
                            Fail(ExecutionError::SelectOutOfRange);
                            break;
                        }
                        value = {0, type};
                        memcpy(&value.Bits, static_cast<unsigned char*>(storage.Address) + index * size, size);
                    }
                    else
                    {
                        if (index >= op.Count - 2)
                        {
                            Fail(ExecutionError::SelectOutOfRange);
                            break;
                        }
                        RegisterWord candidate;
                        Scalar type = Scalar::Unset;
                        for (size_t i = 2; i < op.Count; ++i)
                        {
                            if (!Read(op.Args[i], candidate))
                                break;
                            if (type != Scalar::Unset && type != candidate.Type)
                            {
                                Fail(ExecutionError::TypeMismatch, i);
                                break;
                            }
                            type = candidate.Type;
                            if (i == size_t(index) + 2)
                                value = candidate;
                        }
                        if (Status == ExecutionState::Failed)
                            break;
                    }
                    if (Write(op.Args[1], value))
                        ++PC;
                    break;
                }
                case I::Cast:
                case I::ReinterpretCast:
                    if (Cast(op))
                        ++PC;
                    break;
                case I::New:
                {
                    size_t offset = 0, bytes = 0;
                    if (op.Args[1].Range.ExplicitStart || !Extent(op.Args[1], offset, bytes))
                        break;
                    void* memory = nullptr;
                    const size_t alignment = op.Args[1].Alignment;
                    if (!Host.Memory->Allocate(bytes, alignment ? alignment : 1, memory))
                    {
                        Fail(ExecutionError::OutOfMemory);
                        break;
                    }
                    if (!Write(op.Args[0], {uint64_t(reinterpret_cast<uintptr_t>(memory)), Scalar::Pointer}))
                        Host.Memory->Free(memory);
                    else
                        ++PC;
                    break;
                }
                case I::Free:
                    if (Read(op.Args[0], value))
                    {
                        if (value.Type != Scalar::Pointer)
                        {
                            Fail(ExecutionError::TypeMismatch);
                            break;
                        }
                        if (!Host.Memory->Free(reinterpret_cast<void*>(static_cast<uintptr_t>(value.Bits))))
                        {
                            Fail(ExecutionError::InvalidOperand);
                            break;
                        }
                        ++PC;
                    }
                    break;
                case I::Fill:
                {
                    void* target = nullptr;
                    size_t bytes = 0;
                    if (!Span(op.Args[0], op.Args[1], target, bytes) || !Read(op.Args[2], value))
                        break;
                    if (Floating(value.Type) || value.Type == Scalar::Pointer || value.Type == Scalar::Opaque)
                    {
                        Fail(ExecutionError::InvalidType);
                        break;
                    }
                    if (bytes)
                        memset(target, static_cast<int>(value.Bits & 255), bytes);
                    ++PC;
                    break;
                }
                case I::Copy:
                {
                    void *source = nullptr, *target = nullptr;
                    size_t bytes = 0, capacity = 0;
                    if (!Span(op.Args[0], op.Args[1], source, bytes) || !Span(op.Args[2], op.Args[3], target, capacity))
                        break;
                    if (bytes > capacity)
                    {
                        Fail(ExecutionError::InvalidOperand);
                        break;
                    }
                    if (bytes)
                        memcpy(target, source, bytes);
                    ++PC;
                    break;
                }
                default:
                    if (Arithmetic(op))
                        ++PC;
                    break;
                }
            }
            if (Status == ExecutionState::Running)
                Fail(ExecutionError::MissingReturn);
        }
        catch (...)
        {
            Fail(ExecutionError::HostException);
        }
        Active = false;
        if (Status == ExecutionState::Completed || Status == ExecutionState::Failed)
        {
            ClearLocals();
            for (size_t n = ParameterCount; n > 0; --n)
            {
                auto& cell = Cells[Parameters[n - 1]];
                if (!cell.Reference && cell.CompositeCopy.Data())
                {
                    Text error;
                    if (!cell.CompositeCopy.Reset(error))
                        Fail(ExecutionError::OutOfMemory);
                }
            }
        }
        return Status;
    }

} // namespace VoidScriptRuntime

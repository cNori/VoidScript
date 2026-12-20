// Interpreter lifecycle and public invocation facade.
#include "Internal/InterpreterState.h"
namespace VoidScriptRuntime
{

    Interpreter::~Interpreter()
    {
        delete _impl;
    }
    bool Interpreter::Bind(const AssemblyProgram& program,
                           const InterpreterHost& inputHost,
                           const CallBindings* bindings,
                           ExecutionDiagnostic& diagnostic)
    {
        InterpreterHost host = inputHost;
        if (!host.Memory)
            host.Memory = &_memory;
        diagnostic = {};
        if (_impl && (_impl->Active || _impl->Status == ExecutionState::Suspended))
        {
            diagnostic.Error = ExecutionError::Busy;
            return false;
        }
        Impl* linked = nullptr;
        try
        {
            linked = new Impl;
            linked->Owner = this;
            if (!linked->Link(program, host, bindings))
            {
                diagnostic = linked->Error;
                delete linked;
                return false;
            }
        }
        catch (...)
        {
            delete linked;
            diagnostic.Error = ExecutionError::OutOfMemory;
            return false;
        }
        delete _impl;
        _impl = linked;
        return true;
    }
    ExecutionState Interpreter::Begin(const char* entry)
    {
        if (!_impl)
            return ExecutionState::Empty;
        auto& vm = *_impl;
        if (vm.Active || vm.Status == ExecutionState::Suspended)
        {
            vm.Fail(ExecutionError::Busy);
            return vm.Status;
        }
        size_t start = 0;
        if (entry && *entry)
        {
            start = vm.Label(Text(entry));
            if (start == None)
            {
                vm.Fail(ExecutionError::InvalidEntry);
                return vm.Status;
            }
        }
        if (!vm.Invoked)
        {
            for (size_t i = 0; i < vm.ParameterCount; ++i)
            {
                auto& cell = vm.Cells[vm.Parameters[i]];
                cell.Argument = cell.RootAddress;
                cell.Storage.Address = cell.Reference ? cell.RootAddress : cell.Copy;
                if (!cell.Reference && !cell.Output && cell.Copy != cell.RootAddress)
                {
                    if (cell.CompositeCopy.Data())
                    {
                        AssemblyProgram::Text error;
                        if (!(vm.Host.CopyValue
                                  ? vm.Host.CopyValue(vm.Host.Context, cell.ValueType, cell.Copy, cell.RootAddress)
                                  : cell.CompositeCopy.Assign(cell.RootAddress, error)))
                        {
                            vm.Fail(ExecutionError::OutOfMemory);
                            return vm.Status;
                        }
                    }
                    else
                        memcpy(cell.Copy, cell.RootAddress, cell.CopySize);
                }
            }
            vm.Invoked = true;
        }
        vm.PC = start;
        vm.Error = {};
        if (!vm.InitializeLocals())
            return vm.Status;
        return vm.Run();
    }
    ExecutionState Interpreter::Resume()
    {
        if (!_impl)
            return ExecutionState::Empty;
        if (_impl->Status != ExecutionState::Suspended)
        {
            _impl->Fail(ExecutionError::InvalidEntry);
            return _impl->Status;
        }
        return _impl->Run();
    }
    ExecutionState Interpreter::Invoke(void* const* args, size_t count, const char* entry)
    {
        if (!_impl)
            return ExecutionState::Empty;
        auto& vm = *_impl;
        if (vm.Active || vm.Status == ExecutionState::Suspended)
        {
            vm.Fail(ExecutionError::RecursiveExec);
            return vm.Status;
        }
        if (count != vm.ParameterCount || (count && !args))
        {
            vm.Fail(ExecutionError::InvalidArguments);
            return vm.Status;
        }
        for (size_t i = 0; i < count; ++i)
            if (!args[i])
            {
                vm.Fail(ExecutionError::InvalidArguments, i);
                return vm.Status;
            }
        for (size_t i = 0; i < count; ++i)
        {
            auto& cell = vm.Cells[vm.Parameters[i]];
            cell.Argument = args[i];
            cell.Storage.Address = cell.Reference ? args[i] : cell.Copy;
            if (!cell.Reference && !cell.Output)
            {
                if (cell.CompositeCopy.Data())
                {
                    AssemblyProgram::Text error;
                    if (!(vm.Host.CopyValue ? vm.Host.CopyValue(vm.Host.Context, cell.ValueType, cell.Copy, args[i])
                                            : cell.CompositeCopy.Assign(args[i], error)))
                    {
                        vm.Fail(ExecutionError::OutOfMemory);
                        return vm.Status;
                    }
                }
                else
                    memcpy(cell.Copy, args[i], cell.CopySize);
            }
        }
        vm.Invoked = true;
        return Begin(entry);
    }
    ExecutionState Interpreter::State() const
    {
        return _impl ? _impl->Status : ExecutionState::Empty;
    }
    const ExecutionDiagnostic& Interpreter::Diagnostic() const
    {
        static const ExecutionDiagnostic empty = {ExecutionError::NotBound};
        return _impl ? _impl->Error : empty;
    }
    RegisterWord* Interpreter::Registers()
    {
        return _impl ? _impl->Regs : nullptr;
    }
    RuntimeStorage Interpreter::Storage(const char* name) const
    {
        if (!_impl || !name)
            return {};
        const size_t index = _impl->FindCell(Text(name));
        return index == None ? RuntimeStorage{} : _impl->Cells[index].Storage;
    }
    const char* Interpreter::ErrorName(ExecutionError error)
    {
        switch (error)
        {
        case ExecutionError::None:
            return "None";
        case ExecutionError::NotBound:
            return "NotBound";
        case ExecutionError::InvalidInstruction:
            return "InvalidInstruction";
        case ExecutionError::InvalidOperand:
            return "InvalidOperand";
        case ExecutionError::MissingStorage:
            return "MissingStorage";
        case ExecutionError::ReadOnlyStorage:
            return "ReadOnlyStorage";
        case ExecutionError::InvalidType:
            return "InvalidType";
        case ExecutionError::TypeMismatch:
            return "TypeMismatch";
        case ExecutionError::UninitializedRegister:
            return "UninitializedRegister";
        case ExecutionError::MissingLabel:
            return "MissingLabel";
        case ExecutionError::DuplicateLabel:
            return "DuplicateLabel";
        case ExecutionError::LabelAsValue:
            return "LabelAsValue";
        case ExecutionError::InvalidEntry:
            return "InvalidEntry";
        case ExecutionError::MissingReturn:
            return "MissingReturn";
        case ExecutionError::RecursiveExec:
            return "RecursiveExec";
        case ExecutionError::DivideByZero:
            return "DivideByZero";
        case ExecutionError::ArithmeticOverflow:
            return "ArithmeticOverflow";
        case ExecutionError::InvalidShift:
            return "InvalidShift";
        case ExecutionError::SelectOutOfRange:
            return "SelectOutOfRange";
        case ExecutionError::NativeCall:
            return "NativeCall";
        case ExecutionError::MissingExecHandler:
            return "MissingExecHandler";
        case ExecutionError::ExecHandler:
            return "ExecHandler";
        case ExecutionError::InvalidArguments:
            return "InvalidArguments";
        case ExecutionError::OutOfMemory:
            return "OutOfMemory";
        case ExecutionError::Busy:
            return "Busy";
        case ExecutionError::HostException:
            return "HostException";
        case ExecutionError::UnsupportedInstruction:
            return "UnsupportedInstruction";
        case ExecutionError::Trap:
            return "Trap";
        }
        return "UnknownExecutionError";
    }
    CallError Interpreter::ExecuteAssembly(void* context,
                                           const AssemblyCallTarget& target,
                                           void* const* args,
                                           size_t count)
    {
        auto* parent = static_cast<Impl*>(context);
        auto* child = static_cast<Interpreter*>(target.Instance);
        if (!parent || !child || !child->_impl || child->_impl->SourceProgram != target.Program ||
            (target.Entry != AssemblyCallTarget::DefaultEntry && target.Entry >= target.Program->Code.Count()))
            return CallError::MissingAssemblyExecutor;
        auto& op = parent->Code[parent->PC];
        const ExecutionState state =
            op.Waiting == child
                ? child->Resume()
                : child->Invoke(args,
                                count,
                                target.Entry == AssemblyCallTarget::DefaultEntry
                                    ? nullptr
                                    : target.Program->Code[target.Entry].Paramiters[0].ParamiterText.CStr());
        op.Waiting = state == ExecutionState::Suspended ? child : nullptr;
        if (state == ExecutionState::Failed && child->Diagnostic().Error == ExecutionError::Trap)
        {
            parent->Error = child->Diagnostic();
            parent->Status = ExecutionState::Failed;
            return CallError::Trapped;
        }
        return state == ExecutionState::Completed || state == ExecutionState::Suspended ? CallError::None
                                                                                        : CallError::InvalidSignature;
    }
} // namespace VoidScriptRuntime

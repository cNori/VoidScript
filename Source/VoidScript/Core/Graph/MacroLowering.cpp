#include "Internal/LoweringBuilder.h"

auto NodeLowerer::Builder::FlowMacro(const FlowTask& task) -> bool
{
    auto call = _flowPlacements[task.Instance];
    if (call.MacroEnvironment == SIZE_MAX)
    {
        for (const auto* active : _flowEnvironments[call.Environment].Expansions)
            if (active == call.Original)
                return Fail("Recursive macro/node expansion is not allowed: ", call.Original->Name);
        const auto syntax = FlowParse(*call.Declaration);
        if (syntax == SIZE_MAX)
        {
            const auto& site = _flowSyntax[call.Syntax];
            RelatedPosition related;
            related.Declaration = site.SourceNode;
            related.SourceDeclaration = site.SourceNode;
            related.Line = site.Line;
            related.Column = site.Column;
            related.Message = Text("While expanding macro '");
            related.Message.Append(call.Original->Name);
            related.Message.Append("' at this call.");
            _failurePosition.Related.Add(related);
            return false;
        }
        const auto environment = FlowClone(call.Environment);
        _flowEnvironments[environment].Values.Clear();
        _flowEnvironments[environment].Execs.Clear();
        _flowEnvironments[environment].Pure.Clear();
        _flowEnvironments[environment].Scope = call.Declaration;
        _flowEnvironments[environment].Return = call.After;
        _flowEnvironments[environment].Expansions.Add(call.Original);
        // Rebind only fields declared by this macro's owner, not arbitrary
        // caller locals, parameters or fields.
        if (const auto* owner = NodeLowerer::FindOwner(*_symbols, *call.Original))
        {
            const auto qualified = QualifiedContainer(_symbols, *owner);
            for (size_t n = 0; n < owner->Fields.Count(); ++n)
            {
                const auto* field = owner->GetField(n);
                const bool global = owner->GetKind() == IContainer::ContainerKind::Library;
                if (!global && !qualified.Equals(_program.Owner))
                    continue;
                AssemblyProgram::Field storage;
                storage.Owner = qualified;
                storage.IsGlobal = global;
                storage.Name = global ? AssemblyProgram::GlobalName(qualified, field->Name) : field->Name;
                storage.Type = FunctionLookup(*_symbols, owner).ResolveType(field->DeclaredType);
                storage.IsReadOnly = field->IsConst;
                storage.Declaration = field;
                bool known = false;
                for (const auto& old : _program.Fields)
                    if (old.Owner.Equals(storage.Owner) && old.Name.Equals(storage.Name))
                        known = true;
                if (!known)
                    _program.Fields.Add(storage);
                Binding binding;
                binding.Name = field->Name;
                binding.Operand = global ? storage.Name : Text("this.");
                if (!global)
                    binding.Operand.Append(field->Name);
                binding.Type = storage.Type;
                binding.Writable = !field->IsConst;
                FlowValue(environment, binding);
            }
        }
        for (const auto& value : _flowPlacements[task.Instance].Values)
        {
            const VariableDeclaration* pin = nullptr;
            for (size_t p = 0; p < call.Declaration->Pins.Count(); ++p)
                if (call.Declaration->GetPin(p)->Name.Equals(value.Name))
                    pin = call.Declaration->GetPin(p);
            Binding binding;
            binding.Name = value.Name;
            binding.Operand = value.Operand;
            binding.Type = FunctionLookup(*_symbols, call.Declaration).ResolveType(pin->DeclaredType);
            binding.Writable = !pin->IsConst;
            FlowValue(environment, binding);
        }
        for (size_t p = 0; p < call.Declaration->Pins.Count(); ++p)
        {
            const auto* pin = call.Declaration->GetPin(p);
            if (!FlowIsExec(pin->DeclaredType))
                continue;
            FlowExec exec;
            exec.Name = exec.Pin = pin->Name;
            exec.Shape = pin->DeclaredType.ArrayShape;
            exec.Boundary = true;
            exec.Instance = task.Instance;
            exec.Type = pin->Flow == VariableDeclaration::Direction::Out ? FlowExec::Output : FlowExec::Input;
            FlowExecValue(environment, exec);
        }
        _flowPlacements[task.Instance].MacroEnvironment = environment;
        _flowPlacements[task.Instance].MacroSyntax = syntax;
        call = _flowPlacements[task.Instance];
    }
    auto environment = call.MacroEnvironment;
    size_t body = SIZE_MAX;
    for (auto child : _flowSyntax[call.MacroSyntax].Children)
        if (_flowSyntax[child].Type == FlowSyntax::Entry && _flowSyntax[child].Name.Equals(task.Pin))
            body = _flowSyntax[child].Children[0];
    if (body == SIZE_MAX)
        return FlowScope(call.MacroSyntax, environment, task.After);
    Text first;
    for (size_t p = 0; p < call.Declaration->Pins.Count(); ++p)
    {
        const auto* pin = call.Declaration->GetPin(p);
        if (pin->Flow == VariableDeclaration::Direction::In && FlowIsExec(pin->DeclaredType))
        {
            first = pin->Name;
            break;
        }
    }
    if (!task.Pin.Equals(first))
    {
        environment = FlowClone(environment);
        _flowEnvironments[environment].Return = task.After;
    }
    if (task.Pin.Equals(first) && !FlowScope(call.MacroSyntax, environment, call.After, true))
        return false;
    return FlowScope(body, environment, task.After);
}

auto NodeLowerer::Builder::FlowAsm(const FlowTask& task) -> bool
{
    const auto call = _flowPlacements[task.Instance];
    AssemblyProgram assembly;
    if (!ReadAsm(*call.Declaration, call.Name, assembly))
        return false;
    for (size_t p = 0; p < call.Declaration->Pins.Count(); ++p)
    {
        const auto* pin = call.Declaration->GetPin(p);
        if (pin->Flow == VariableDeclaration::Direction::Out && FlowIsExec(pin->DeclaredType))
            assembly.ExecOutputs.Add(pin->Name);
    }
    Text error;
    if (!AssemblyOptimizer::ExpandLinks(assembly, error))
        return Fail("Cannot expand local ASM links: ", error);
    const auto label = [&](const Text& name)
    {
        Text value = task.Label;
        value.Append("_asm_");
        value.Append(name.CStr());
        return value;
    };
    bool entry = false;
    for (const auto& op : assembly.Code)
        if (op.Kind == I::Label && op.Paramiters[0].ParamiterText.Equals(task.Pin))
            entry = true;
    if (!entry)
        return Fail("ASM entry has no matching label: ", task.Pin);
    AssemblyProgram::Origin origin;
    origin.Node = call.Declaration->Name;
    origin.Instance = call.Name;
    FlowJump(label(task.Pin), origin);
    for (size_t i = 0; i < assembly.Code.Count(); ++i)
    {
        auto op = assembly.Code[i];
        const auto source = assembly.Origins[i];
        if (op.Kind == I::Return)
        {
            FlowJump(task.After, source);
            continue;
        }
        if ((op.Kind == I::Jump || op.Kind == I::Link) &&
            assembly.IsExecOutput(op.Paramiters[op.Paramiters.Count() - 1].ParamiterText))
        {
            const auto target = op.Paramiters[op.Paramiters.Count() - 1].ParamiterText;
            const Text continuation = op.Kind == I::Link ? FlowFresh() : task.After;
            const Text callback = FlowCallback(task.Instance, target, continuation);
            if (op.Kind == I::Jump && op.Paramiters.Count() == 2)
            {
                op.Paramiters[1].ParamiterText = callback;
                _program.Code.Add(op);
                _program.Origins.Add(source);
            }
            else
                FlowJump(callback, source);
            if (op.Kind == I::Link)
                EmitLabel(continuation, source);
            continue;
        }
        bool immediate = false;
        for (size_t p = 0; p < op.Paramiters.Count(); ++p)
        {
            auto& text = op.Paramiters[p].ParamiterText;
            bool mapped = false;
            for (const auto& local : assembly.Code)
                if (local.Kind == I::Label && text.Equals(local.Paramiters[0].ParamiterText))
                {
                    text = label(text);
                    mapped = true;
                    break;
                }
            if (mapped)
                continue;
            for (const auto& value : call.Values)
            {
                if (text.Equals(value.Name))
                {
                    if (op.Kind == I::Load && p == 1 && Immediate(value.Operand))
                        immediate = true;
                    text = value.Operand;
                    break;
                }
                if (text.Length() > value.Name.Length() && text[value.Name.Length()] == '.' &&
                    text.Substring(0, value.Name.Length()).Equals(value.Name))
                {
                    Text member = value.Operand;
                    member.Append(text.Substring(value.Name.Length()).CStr());
                    text = member;
                    break;
                }
            }
        }
        if (immediate)
            op.Kind = I::Move;
        _program.Code.Add(op);
        _program.Origins.Add(source);
    }
    return !_error.Length();
}

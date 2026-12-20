#include "Internal/LoweringBuilder.h"

auto NodeLowerer::Builder::FlowCallback(size_t instance, const Text& pin, const Text& after) -> Text
{
    for (const auto& task : _flowTasks)
        if (task.Type == FlowTask::Callback && task.Instance == instance && task.Pin.Equals(pin) &&
            task.After.Equals(after))
            return task.Label;
    FlowTask task;
    task.Type = FlowTask::Callback;
    task.Instance = instance;
    task.Pin = pin;
    task.After = after;
    task.Label = FlowFresh();
    const auto label = task.Label;
    _flowTasks.Add(task);
    return label;
}

auto NodeLowerer::Builder::FlowPlacementFor(size_t syntax, size_t environment) const -> size_t
{
    for (size_t i = 0; i < _flowPlacements.Count(); ++i)
        if (_flowPlacements[i].Syntax == syntax && _flowPlacements[i].Environment == environment)
            return i;
    return SIZE_MAX;
}

auto NodeLowerer::Builder::FlowRegister(size_t syntax, size_t environment, const Text& after) -> bool
{
    for (size_t i = 0; i < _flowPlacements.Count(); ++i)
        if (_flowPlacements[i].Syntax == syntax && _flowPlacements[i].Environment == environment)
            return true;
    const auto* declaration = FlowControl(syntax, environment);
    if (_error.Length())
        return false;
    if (!declaration)
        return true;
    FlowPlacement placement;
    placement.Syntax = syntax;
    placement.Environment = environment;
    placement.Declaration = declaration;
    placement.Original = declaration;
    placement.After = after;
    placement.Name = _flowSyntax[syntax].Name.Length() ? _flowSyntax[syntax].Name : FlowFresh();
    Text name;
    if (!FlowSplit(_flowSyntax[syntax].Expression, name, placement.Arguments))
        return false;
    // Callback array extents are known before ASM preprocessing. Sparse
    // connections still reserve every element through the highest index.
    FunctionLookup::ArrayBindings counts;
    for (size_t p = 0; p < declaration->Pins.Count(); ++p)
    {
        const auto* pin = declaration->GetPin(p);
        if (!FlowIsExec(pin->DeclaredType) || !pin->DeclaredType.IsArray())
            continue;
        size_t extent = 0;
        if (_flowSyntax[syntax].Children.Count())
            for (auto callback : _flowSyntax[_flowSyntax[syntax].Children[0]].Children)
            {
                const auto& label = _flowSyntax[callback].Name;
                Text prefix = pin->Name;
                prefix.Append("[");
                if (label.Length() > prefix.Length() + 1 && label.Substring(0, prefix.Length()).Equals(prefix) &&
                    label[label.Length() - 1] == ']')
                {
                    size_t index = 0;
                    for (size_t n = prefix.Length(); n + 1 < label.Length(); ++n)
                    {
                        if (!VEUtils::IsDigit(label[n]) || index > (SIZE_MAX - size_t(label[n] - '0')) / 10)
                            return Fail("Invalid callback array index: ", label);
                        index = index * 10 + size_t(label[n] - '0');
                    }
                    if (index == SIZE_MAX)
                        return Fail("Callback extent overflow.");
                    if (index + 1 > extent)
                        extent = index + 1;
                }
            }
        auto shape = pin->DeclaredType.ArrayShape;
        if (shape.Length() > 2 && (VEUtils::IsLetter(shape[1]) || shape[1] == '_'))
        {
            FunctionLookup::ArrayBinding binding;
            binding.Name = shape.Substring(1, shape.Length() - 2);
            binding.Count = extent;
            bool known = false;
            for (const auto& old : counts)
                if (old.Name.Equals(binding.Name))
                {
                    if (old.Count != extent)
                        return Fail("Conflicting shared exec array extent: ", binding.Name);
                    known = true;
                }
            if (!known)
                counts.Add(binding);
        }
    }
    if (counts.Count())
    {
        Text error;
        const auto generated = FunctionLookup::SpecializeArrays(*declaration, counts, error);
        if (!generated)
            return Fail("Cannot specialize exec array: ", error);
        _program.DeclarationOwners.Add(generated);
        placement.Declaration = static_cast<NodeDeclaration*>(generated.Get());
    }
    const auto id = _flowPlacements.Count();
    _flowPlacements.Add(placement);
    if (placement.Declaration->NeedsImplicitExecutionPins())
    {
        FlowExec input;
        input.Name = placement.Name;
        input.Name.Append(".exec");
        input.Pin = Text("exec");
        input.Instance = id;
        input.Type = FlowExec::Input;
        FlowExecValue(environment, input);
        FlowExec output;
        output.Name = placement.Name;
        output.Name.Append(".then");
        output.Pin = Text("then");
        output.Instance = id;
        output.Type = FlowExec::Output;
        FlowExecValue(environment, output);
    }
    else
        for (size_t p = 0; p < placement.Declaration->Pins.Count(); ++p)
        {
            const auto* pin = placement.Declaration->GetPin(p);
            Text display = placement.Name;
            display.Append(".");
            display.Append(pin->Name.CStr());
            if (FlowIsExec(pin->DeclaredType))
            {
                FlowExec exec;
                exec.Type = pin->Flow == VariableDeclaration::Direction::In ? FlowExec::Input : FlowExec::Output;
                exec.Name = display;
                exec.Pin = pin->Name;
                exec.Shape = pin->DeclaredType.ArrayShape;
                exec.Instance = id;
                FlowExecValue(environment, exec);
            }
            else if (pin->Flow == VariableDeclaration::Direction::Out)
            {
                Binding binding;
                binding.Name = display;
                binding.Type = FunctionLookup(*_symbols, declaration).ResolveType(pin->DeclaredType);
                binding.Operand = Slot(*pin, display, false, false, declaration);
                binding.Writable = false;
                FlowValue(environment, binding);
                Argument value;
                value.Name = pin->Name;
                value.Operand = binding.Operand;
                value.Output = true;
                _flowPlacements[id].Values.Add(value);
            }
        }
    if (_flowSyntax[syntax].Children.Count())
    {
        VEUtils::Array<Text> used;
        for (auto callback : _flowSyntax[_flowSyntax[syntax].Children[0]].Children)
        {
            if (_flowSyntax[callback].Type != FlowSyntax::Entry)
                return Fail("Expected named output callback.");
            const auto& callbackSyntax = _flowSyntax[callback];
            _cursorPosition = {callbackSyntax.SourceNode, callbackSyntax.Line, callbackSyntax.Column};
            const auto& label = callbackSyntax.Name;
            for (const auto& old : used)
                if (old.Equals(label))
                    return Fail("Duplicate callback: ", label);
            used.Add(label);
            bool found = false;
            for (size_t p = 0; p < placement.Declaration->Pins.Count(); ++p)
            {
                const auto* pin = placement.Declaration->GetPin(p);
                Text selected;
                if (pin->Flow == VariableDeclaration::Direction::Out && FlowIsExec(pin->DeclaredType) &&
                    FlowPinMatch(pin->Name, pin->DeclaredType.ArrayShape, label, selected))
                    found = true;
                if (_error.Length())
                    return false;
            }
            if (!found)
                return Fail("Callback does not name a declared exec output: ", label);
        }
    }
    return true;
}

auto NodeLowerer::Builder::FlowInvoke(size_t instance, const Text& pin, const Text& after) -> Text
{
    for (const auto& task : _flowTasks)
        if (task.Type == FlowTask::Invoke && task.Instance == instance && task.Pin.Equals(pin) &&
            task.After.Equals(after))
            return task.Label;
    FlowTask task;
    task.Type = FlowTask::Invoke;
    task.Instance = instance;
    task.Pin = pin;
    task.After = after;
    task.Label = FlowFresh();
    _flowTasks.Add(task);
    return task.Label;
}

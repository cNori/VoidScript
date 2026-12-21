#include "Internal/LoweringBuilder.h"

auto NodeLowerer::Builder::FlowFresh() -> Text
{
    return NumberName("__vs_flow_", _flowSerial++);
}

auto NodeLowerer::Builder::FlowIsExec(const TypeInfo& type) -> bool
{
    return type.Name.Equals(Text("exec"));
}

auto NodeLowerer::Builder::FlowActivate(size_t environment) -> void
{
    _bindings = _flowEnvironments[environment].Values;
    _sourceRoot = _flowEnvironments[environment].Scope;
    _flowActive = environment;
}

auto NodeLowerer::Builder::FlowSave(size_t environment) -> void
{
    _flowEnvironments[environment].Values = _bindings;
}

auto NodeLowerer::Builder::FlowClone(size_t environment) -> size_t
{
    auto copy = _flowEnvironments[environment];
    const auto index = _flowEnvironments.Count();
    _flowEnvironments.Add(copy);
    return index;
}

auto NodeLowerer::Builder::FlowValue(size_t environment, const Binding& value) -> void
{
    for (auto& old : _flowEnvironments[environment].Values)
        if (old.Name.Equals(value.Name))
        {
            old = value;
            return;
        }
    _flowEnvironments[environment].Values.Add(value);
}

auto NodeLowerer::Builder::FlowExecValue(size_t environment, const FlowExec& value) -> void
{
    for (auto& old : _flowEnvironments[environment].Execs)
        if (old.Name.Equals(value.Name))
        {
            old = value;
            return;
        }
    _flowEnvironments[environment].Execs.Add(value);
}

auto NodeLowerer::Builder::FlowJump(const Text& target, const AssemblyProgram::Origin& origin) -> void
{
    Text line("jump ");
    line.Append(target.CStr());
    line.Append(";");
    Emit(line.CStr(), origin);
}

auto NodeLowerer::Builder::FlowSplit(const Text& expression, Text& name, VEUtils::Array<Text>& arguments) -> bool
{
    const auto tokens = Tokenizer::Tokenize(expression);
    size_t i = 0;
    while (i < tokens.Count() && !tokens[i].text.Equals(Text("(")))
    {
        if (!tokens[i].IsTrivia())
            name.Append(tokens[i].text.CStr());
        ++i;
    }
    if (!name.Length() || i == tokens.Count())
        return Fail("Expected a source call: ", expression);
    ++i;
    int depth = 0;
    Text value;
    for (; i < tokens.Count(); ++i)
    {
        const auto& token = tokens[i];
        if (token.IsTrivia())
            continue;
        const auto& t = token.text;
        if (!depth && (t.Equals(Text(",")) || t.Equals(Text(")"))))
        {
            if (value.Length())
                arguments.Add(value);
            else if (t.Equals(Text(",")))
                return Fail("Missing argument in ", name);
            value.Clear();
            if (t.Equals(Text(")")))
                return true;
            continue;
        }
        if (t.Equals(Text("(")) || t.Equals(Text("[")))
            ++depth;
        else if (t.Equals(Text(")")) || t.Equals(Text("]")))
            --depth;
        value.Append(t.CStr());
    }
    return Fail("Unclosed source call: ", name);
}

auto NodeLowerer::Builder::FlowPinMatch(const Text& name, const Text& shape, const Text& target, Text& pin) -> bool
{
    if (target.Equals(name))
    {
        if (shape.Length())
            return Fail("Exec array requires an element index: ", target);
        pin = name;
        return true;
    }
    Text prefix = name;
    prefix.Append("[");
    if (target.Length() <= prefix.Length() || !target.Substring(0, prefix.Length()).Equals(prefix))
        return false;
    if (!shape.Length())
        return Fail("Scalar exec pin cannot be indexed: ", target);
    if (target[target.Length() - 1] != ']')
        return Fail("Invalid exec array index: ", target);
    size_t index = 0;
    for (size_t n = prefix.Length(); n + 1 < target.Length(); ++n)
    {
        if (!VEUtils::IsDigit(target[n]) || index > (SIZE_MAX - size_t(target[n] - '0')) / 10)
            return Fail("Invalid exec array index: ", target);
        index = index * 10 + size_t(target[n] - '0');
    }
    if (target.Length() == prefix.Length() + 1)
        return Fail("Exec array index is empty: ", target);
    size_t count = 0;
    if (shape.Length() < 3)
        return Fail("Exec array extent must be specialized: ", name);
    for (size_t n = 1; n + 1 < shape.Length(); ++n)
    {
        if (!VEUtils::IsDigit(shape[n]) || count > (SIZE_MAX - size_t(shape[n] - '0')) / 10)
            return Fail("Exec array extent must be specialized: ", name);
        count = count * 10 + size_t(shape[n] - '0');
    }
    if (index >= count)
        return Fail("Exec array index is out of bounds: ", target);
    pin = target;
    return true;
}

auto NodeLowerer::Builder::FlowFindExec(size_t environment, const Text& target, FlowExec& result) -> bool
{
    for (const auto& item : _flowEnvironments[environment].Execs)
    {
        Text pin;
        if (FlowPinMatch(item.Name, item.Shape, target, pin))
        {
            result = item;
            result.Pin.Append(target.Substring(item.Name.Length()));
            return true;
        }
        if (_error.Length())
            return false;
    }
    return false;
}

auto NodeLowerer::Builder::FlowExecSource(size_t environment, const Text& expression) -> bool
{
    FlowExec pin;
    if (!FlowFindExec(environment, expression, pin))
        return _error.Length() ? false : Fail("Unknown exec source: ", expression);
    if ((pin.Boundary && pin.Type != FlowExec::Input) || (!pin.Boundary && pin.Type != FlowExec::Output))
        return Fail("Exec source must be a containing input or a node output: ", expression);
    return true;
}

auto NodeLowerer::Builder::FlowValidateEntries(size_t syntax, const NodeDeclaration& declaration) -> bool
{
    VEUtils::Array<Text> used;
    for (auto index : _flowSyntax[syntax].Children)
    {
        const auto& item = _flowSyntax[index];
        if (item.Type != FlowSyntax::Entry)
            continue;
        _cursorPosition = {item.SourceNode, item.Line, item.Column};
        for (const auto& old : used)
            if (old.Equals(item.Name))
                return Fail("Duplicate exec input entry: ", item.Name);
        used.Add(item.Name);
        bool found = false;
        for (size_t n = 0; n < declaration.Pins.Count(); ++n)
        {
            const auto* pin = declaration.GetPin(n);
            if (pin->Flow != VariableDeclaration::Direction::In || !FlowIsExec(pin->DeclaredType))
                continue;
            Text selected;
            if (FlowPinMatch(pin->Name, pin->DeclaredType.ArrayShape, item.Name, selected))
            {
                found = true;
                break;
            }
            if (_error.Length())
                return false;
        }
        if (!found)
            return Fail("Entry does not name a declared exec input: ", item.Name);
    }
    return true;
}

auto NodeLowerer::Builder::FlowControl(size_t syntax, size_t environment) -> const NodeDeclaration*
{
    Text name;
    VEUtils::Array<Text> arguments;
    if (!FlowSplit(_flowSyntax[syntax].Expression, name, arguments))
        return nullptr;
    auto named = FunctionLookup(*_symbols, _flowEnvironments[environment].Scope).Collect(name.CStr());
    if (!named.Count())
    {
        size_t dot = name.Length();
        while (dot && name[dot - 1] != '.')
            --dot;
        if (dot)
            for (const auto& binding : _flowEnvironments[environment].Values)
                if (binding.Name.Equals(name.Substring(0, dot - 1)))
                {
                    const auto type =
                        FunctionLookup(*_symbols, _flowEnvironments[environment].Scope).ResolveType(binding.Type);
                    Text member = type.Name;
                    member.Append(".");
                    member.Append(name.Substring(dot));
                    named = FunctionLookup(*_symbols, _flowEnvironments[environment].Scope).Collect(member.CStr());
                    break;
                }
    }
    const NodeDeclaration* result = nullptr;
    for (const auto& candidate : named)
        if (candidate.GetNode()->GetExecutionKind() == NodeDeclaration::ExecutionKind::Explicit)
        {
            if (result)
            {
                Fail("Resolve overloaded explicit flow before binding: ", name);
                return nullptr;
            }
            result = candidate.GetNode();
        }
    if (!result && _flowSyntax[syntax].Name.Length() && named.Count() == 1 &&
        named[0].GetNode()->NeedsImplicitExecutionPins())
        result = named[0].GetNode();
    return result;
}

auto NodeLowerer::Builder::FlowCallbackSyntax(size_t placement, const Text& pin) const -> size_t
{
    const auto& syntax = _flowSyntax[_flowPlacements[placement].Syntax];
    if (!syntax.Children.Count())
        return SIZE_MAX;
    for (auto index : _flowSyntax[syntax.Children[0]].Children)
        if (_flowSyntax[index].Name.Equals(pin))
            return _flowSyntax[index].Children[0];
    return SIZE_MAX;
}

auto NodeLowerer::Builder::FlowBlock(size_t syntax, size_t environment, const Text& after) -> Text
{
    FlowTask task;
    task.Syntax = syntax;
    task.Environment = environment;
    task.After = after;
    task.Label = FlowFresh();
    const auto label = task.Label;
    _flowTasks.Add(task);
    return label;
}

auto NodeLowerer::Builder::FlowScheduleRest(size_t instance) -> void
{
    auto& placement = _flowPlacements[instance];
    if (placement.Rest == SIZE_MAX || placement.RestScheduled)
        return;
    FlowTask task;
    task.Syntax = placement.Rest;
    task.Environment = placement.Environment;
    task.After = placement.RestAfter;
    task.Label = placement.After;
    placement.RestScheduled = true;
    _flowTasks.Add(task);
}

auto NodeLowerer::Builder::FlowTransfer(size_t environment,
                                        Text target,
                                        const Text& after,
                                        const AssemblyProgram::Origin& origin) -> bool
{
    Text own = _flowEnvironments[environment].Scope->Name;
    own.Append(".");
    if (target.Length() > own.Length() && target.Substring(0, own.Length()).Equals(own))
        target = target.Substring(own.Length());
    FlowExec resolved;
    bool found = false;
    found = FlowFindExec(environment, target, resolved);
    if (_error.Length())
        return false;
    if (!found)
        return Fail("Unresolved exec connection: ", target);
    if (!resolved.Boundary && resolved.Type == FlowExec::Output)
        return Fail("Cannot enter a node through an exec output: ", target);
    if (resolved.Type == FlowExec::Input)
    {
        if (resolved.Instance == SIZE_MAX)
        {
            FlowJump(resolved.Label, origin);
            return true;
        }
        const auto& placement = _flowPlacements[resolved.Instance];
        Text first;
        for (size_t p = 0; p < placement.Declaration->Pins.Count(); ++p)
        {
            const auto* pin = placement.Declaration->GetPin(p);
            if (pin->Flow == VariableDeclaration::Direction::In && FlowIsExec(pin->DeclaredType))
            {
                first = pin->Name;
                break;
            }
        }
        if (placement.Declaration->NeedsImplicitExecutionPins())
            first = Text("exec");
        const Text continuation = resolved.Pin.Equals(first) ? placement.After : after;

        FlowJump(FlowInvoke(resolved.Instance, resolved.Pin, continuation), origin);
        FlowScheduleRest(resolved.Instance);
        return true;
    }
    if (resolved.Instance == SIZE_MAX)
    {
        Text line("link ");
        line.Append(resolved.Pin.CStr());
        line.Append(";");
        Emit(line.CStr(), origin);
        FlowJump(after, origin);
        return true;
    }
    FlowJump(FlowCallback(resolved.Instance, resolved.Pin, after), origin);
    return true;
}

auto NodeLowerer::Builder::FlowLocals(size_t syntax, size_t environment, const AssemblyProgram::Origin& origin) -> bool
{
    Text source("node __vs_locals() { ");
    source.Append(_flowSyntax[syntax].Expression.CStr());
    source.Append(" }");
    Source parsed;
    parsed.Parshe(source);
    if (parsed.HasErrors() || parsed.Anchors.Count() != 1)
        return Fail("Cannot parse local declarations.");
    const auto anchor = parsed.Anchors[0];
    _program.DeclarationOwners.Add(anchor);
    const auto* node = static_cast<NodeDeclaration*>(anchor.Get());
    const auto initialize = [&](const VariableDeclaration& parsedLocal) -> bool
    {
        const VariableDeclaration* metadata = &parsedLocal;
        if (const auto* scope = _flowEnvironments[environment].Scope)
            for (const auto& field : scope->Fields)
            {
                const auto* original = static_cast<const VariableDeclaration*>(field.Get());
                if (original->Type != VariableDeclaration::Kind::Local || !original->Name.Equals(parsedLocal.Name))
                    continue;
                Text expected, actual;
                for (const auto& token : original->TypeTokens)
                    if (!token.IsTrivia())
                        expected.Append(token.text);
                for (const auto& token : parsedLocal.TypeTokens)
                    if (!token.IsTrivia())
                        actual.Append(token.text);
                if (original->Construct || expected.Equals(actual))
                {
                    metadata = original;
                    break;
                }
            }
        const auto& local = *metadata;
        Binding binding;
        binding.Name = local.Name;
        binding.Type = FunctionLookup(*_symbols, _flowEnvironments[environment].Scope).ResolveType(local.DeclaredType);
        binding.Operand = Slot(local, local.Name, false, false, _flowEnvironments[environment].Scope);
        binding.Writable = !local.IsConst;
        FlowValue(environment, binding);
        if (local.HasDefault && local.Default &&
            (binding.Type.Type == TypeInfo::Kind::Bit ||
             ((local.Default->IsArray || local.Default->IsGroup) &&
              (binding.Type.IsArray() || binding.Type.Format || binding.Type.Type == TypeInfo::Kind::Struct))))
            return true;
        if (local.HasDefault && local.Default)
        {
            FlowActivate(environment);
            Text value;
            FunctionLookup::Argument type;
            if (!SourceValue(Tokens(local.Default->Tokens), value, type))
                return false;
            Text operand;
            VariableDeclaration formal = local;
            formal.IsReference = false;
            if (!Operand(value, formal, operand))
                return false;
            CopyValue(operand, binding.Operand, origin);
            FlowSave(environment);
        }
        return true;
    };
    for (size_t i = 0; i < node->Fields.Count(); ++i)
        if (node->GetField(i)->Type == VariableDeclaration::Kind::Local && !initialize(*node->GetField(i)))
            return false;
    for (const auto& local : node->Locals)
        if (!initialize(local))
            return false;
    return true;
}

auto NodeLowerer::Builder::FlowPureValue(const Text& expression,
                                         Text& value,
                                         FunctionLookup::Argument& type,
                                         bool& handled) -> bool
{
    handled = false;
    if (_flowActive == SIZE_MAX)
        return true;
    const auto environment = _flowActive;
    for (size_t p = 0; p < _flowEnvironments[environment].Pure.Count(); ++p)
    {
        const auto pure = _flowEnvironments[environment].Pure[p];
        Text prefix = pure.Name;
        prefix.Append(".");
        if (!expression.Equals(pure.Name) &&
            !(expression.Length() > prefix.Length() && expression.Substring(0, prefix.Length()).Equals(prefix)))
            continue;
        handled = true;
        if (pure.Evaluating)
            return Fail("Cyclic pure data dependency: ", pure.Name);
        _flowEnvironments[environment].Pure[p].Evaluating = true;
        Text call = pure.Expression;
        if (expression.Length() > pure.Name.Length())
            call.Append(expression.Substring(pure.Name.Length()).CStr());
        const auto previousPosition = _cursorPosition;
        _cursorPosition = pure.Position;
        const bool result = SourceCall(call, Text(), true, value);
        _cursorPosition = previousPosition;
        _flowEnvironments[environment].Pure[p].Evaluating = false;
        if (!result)
            return false;
        for (const auto& binding : _bindings)
            if (binding.Name.Equals(value))
            {
                type.Type = binding.Type;
                type.IsLValue = true;
                type.IsReadOnly = !binding.Writable;
                return true;
            }
        return Fail("Pure output has no typed storage: ", value);
    }
    return true;
}

auto NodeLowerer::Builder::FlowDeferPure(size_t syntax, size_t environment) -> bool
{
    const auto& item = _flowSyntax[syntax];
    if (!item.Name.Length())
        return false;
    Text name;
    VEUtils::Array<Text> arguments;
    if (!FlowSplit(item.Expression, name, arguments))
        return false;
    size_t dot = name.Length();
    while (dot && name[dot - 1] != '.')
        --dot;
    if (dot)
    {
        const auto base = name.Substring(0, dot - 1);
        for (const auto& binding : _bindings)
            if (binding.Name.Equals(base))
            {
                auto type = FunctionLookup(*_symbols, _flowEnvironments[environment].Scope).ResolveType(binding.Type);
                if (type.Type == TypeInfo::Kind::Graph)
                {
                    Text member = type.Name;
                    member.Append(".");
                    member.Append(name.Substring(dot));
                    name = member;
                }
                break;
            }
    }
    const auto candidates = FunctionLookup(*_symbols, _flowEnvironments[environment].Scope).Collect(name.CStr());
    if (!candidates.Count())
        return false;
    for (const auto& candidate : candidates)
        if (candidate.GetNode()->GetExecutionKind() != NodeDeclaration::ExecutionKind::Pure ||
            candidate.GetNode()->Name.Equals(Text("Make")))
            return false;
    for (const auto& old : _flowEnvironments[environment].Pure)
        if (old.Name.Equals(item.Name))
            return true;
    FlowPure value;
    value.Name = item.Name;
    value.Expression = item.Expression;
    value.Position = {item.SourceNode, item.Line, item.Column};
    _flowEnvironments[environment].Pure.Add(value);
    return true;
}

auto NodeLowerer::Builder::FlowScope(size_t syntax, size_t environment, const Text& after, bool definitionsOnly) -> bool
{
    const auto children = _flowSyntax[syntax].Children;
    for (size_t position = 0; position < children.Count(); ++position)
    {
        const auto index = children[position];
        if (_flowSyntax[index].Type != FlowSyntax::Call)
            continue;
        const auto item = _flowSyntax[index];
        _cursorPosition = {item.SourceNode, item.Line, item.Column};
        if (!FlowRegister(index, environment, after))
            return false;
        const auto id = FlowPlacementFor(index, environment);
        if (id != SIZE_MAX && _flowPlacements[id].Declaration->NeedsImplicitExecutionPins() &&
            _flowPlacements[id].Rest == SIZE_MAX && position + 1 < children.Count())
        {
            FlowSyntax rest;
            for (size_t n = position + 1; n < children.Count(); ++n)
                rest.Children.Add(children[n]);
            _flowPlacements[id].Rest = _flowSyntax.Count();
            _flowSyntax.Add(rest);
            _flowPlacements[id].RestAfter = after;
            _flowPlacements[id].After = FlowFresh();
        }
        FlowActivate(environment);
        FlowDeferPure(index, environment);
        if (_error.Length())
            return false;
    }
    AssemblyProgram::Origin origin;
    origin.Node = _flowEnvironments[environment].Scope->Name;
    for (size_t position = 0; position < children.Count(); ++position)
    {
        const auto index = children[position];
        const auto item = _flowSyntax[index];
        origin.Line = item.Line;
        _cursorPosition = {item.SourceNode, item.Line, item.Column};
        if (item.Type == FlowSyntax::Entry)
            continue;
        if (item.Type == FlowSyntax::Return)
        {
            FlowJump(_flowEnvironments[environment].Return, origin);
            return true;
        }
        if (item.Type == FlowSyntax::Goto)
            return FlowTransfer(environment, item.Expression, after, origin);
        if (item.Type == FlowSyntax::Local)
        {
            if (!FlowLocals(index, environment, origin))
                return false;
            continue;
        }
        if (item.Type != FlowSyntax::Call)
            continue;
        const auto placement = FlowPlacementFor(index, environment);
        if (placement != SIZE_MAX)
        {
            if (definitionsOnly)
                continue;
            if (_flowPlacements[placement].Declaration->NeedsImplicitExecutionPins())
            {
                FlowJump(FlowInvoke(placement, Text("exec"), _flowPlacements[placement].After), origin);
                FlowScheduleRest(placement);
                return true;
            }
            // Explicit flow owns its callbacks. Only implicit functions
            // attach the next statement to their output chain.
            _flowPlacements[placement].After = after;
            Text first;
            for (size_t p = 0; p < _flowPlacements[placement].Declaration->Pins.Count(); ++p)
            {
                const auto* pin = _flowPlacements[placement].Declaration->GetPin(p);
                if (pin->Flow == VariableDeclaration::Direction::In && FlowIsExec(pin->DeclaredType))
                {
                    first = pin->Name;
                    break;
                }
            }
            FlowJump(FlowInvoke(placement, first, after), origin);
            return true;
        }
        if (item.Children.Count())
            return Fail("Callback scopes require declared exec outputs: ", item.Expression);
        if (FlowDeferPure(index, environment))
            continue;
        FlowActivate(environment);
        Text ignored;
        if (!SourceCall(item.Expression, item.Name, false, ignored))
            return false;
        FlowSave(environment);
    }
    if (!definitionsOnly)
        FlowJump(after, origin);
    return !_error.Length();
}

auto NodeLowerer::Builder::FlowPrepareValues(size_t placement, size_t environment) -> bool
{
    auto call = _flowPlacements[placement];
    size_t argument = 0;
    VEUtils::Array<Argument> values = call.Values;
    for (size_t p = 0; p < call.Declaration->Pins.Count(); ++p)
    {
        const auto* pin = call.Declaration->GetPin(p);
        if (pin->Flow != VariableDeclaration::Direction::In)
            continue;
        if (FlowIsExec(pin->DeclaredType))
        {
            if (argument < call.Arguments.Count())
            {
                FlowExec source;
                if (FlowFindExec(environment, call.Arguments[argument], source))
                {
                    if (!FlowExecSource(environment, call.Arguments[argument]))
                        return false;
                    ++argument;
                }
                else if (_error.Length())
                    return false;
                else if (!p && !_flowSyntax[call.Syntax].Name.Length())
                    return Fail("Unknown exec source: ", call.Arguments[argument]);
            }
            else if (!p && !_flowSyntax[call.Syntax].Name.Length())
                return Fail("Missing exec source for input: ", pin->Name);
            continue;
        }
        Text expression;
        if (argument < call.Arguments.Count())
            expression = call.Arguments[argument++];
        else if (pin->HasDefault && pin->Default)
            expression = Tokens(pin->Default->Tokens);
        else
            return Fail("Missing data argument: ", pin->Name);
        FlowActivate(environment);
        Text value;
        FunctionLookup::Argument type;
        if (!SourceValue(expression, value, type))
            return false;
        Text bound;
        if (!Operand(value, *pin, bound, call.Declaration))
            return false;
        FlowSave(environment);
        Argument input;
        input.Name = pin->Name;
        if (pin->IsReference)
            input.Operand = bound;
        else
        {
            input.Operand = Slot(*pin, call.Name, false, false, call.Declaration);
            AssemblyProgram::Origin origin;
            origin.Node = call.Declaration->Name;
            origin.Instance = call.Name;
            CopyValue(bound, input.Operand, origin);
        }
        values.Add(input);
    }
    if (argument != call.Arguments.Count())
        return Fail("Too many data/exec arguments in ", call.Name);
    _flowPlacements[placement].Values = values;
    return true;
}

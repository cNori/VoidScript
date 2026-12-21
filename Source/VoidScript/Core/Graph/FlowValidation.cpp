#include "Internal/LoweringBuilder.h"
#include "Names.h"

auto NodeLowerer::Builder::FlowValidateAccess(size_t root, const NodeDeclaration& declaration) -> bool
{
    VEUtils::Array<FlowAccessCall> calls;
    VEUtils::Array<size_t> order;
    VEUtils::Array<unsigned char> belongs;
    belongs.Resize(_flowSyntax.Count());
    VEUtils::Array<size_t> parents;
    parents.Resize(_flowSyntax.Count());
    for (auto& parent : parents)
        parent = SIZE_MAX;
    const auto encloses = [&](size_t outer, size_t inner) -> bool
    {
        for (size_t scope = inner; scope != SIZE_MAX; scope = parents[scope])
            if (scope == outer)
                return true;
        return false;
    };
    const auto collect = [&](auto&& self, size_t scope, size_t parent) -> bool
    {
        parents[scope] = parent;
        for (auto index : _flowSyntax[scope].Children)
        {
            parents[index] = scope;
            belongs[index] = 1;
            order.Add(index);
            const auto& item = _flowSyntax[index];
            if (item.Type == FlowSyntax::Call)
            {
                Text name;
                VEUtils::Array<Text> args;
                if (!FlowSplit(item.Expression, name, args))
                    return false;
                auto candidates = FunctionLookup(*_symbols, &declaration).Collect(name.CStr());
                if (!candidates.Count())
                {
                    size_t dot = name.Length();
                    while (dot && name[dot - 1] != '.')
                        --dot;
                    if (dot)
                        for (const auto& binding : _bindings)
                            if (binding.Name.Equals(name.Substring(0, dot - 1)))
                            {
                                const auto type = FunctionLookup(*_symbols, &declaration).ResolveType(binding.Type);
                                Text member = type.Name;
                                member.Append(".");
                                member.Append(name.Substring(dot));
                                candidates = FunctionLookup(*_symbols, &declaration).Collect(member.CStr());
                                break;
                            }
                }
                FlowAccessCall call;
                call.Syntax = index;
                call.Name = item.Name;
                if (candidates.Count())
                {
                    call.Declaration = candidates[0].GetNode();
                    call.Pure = true;
                    for (const auto& candidate : candidates)
                    {
                        call.Pure = call.Pure && candidate.GetNode()->IsPure;
                        call.Explicit = call.Explicit || candidate.GetNode()->GetExecutionKind() ==
                                                             NodeDeclaration::ExecutionKind::Explicit;
                    }
                }
                if (call.Name.Length())
                    for (const auto& old : calls)
                        if (old.Name.Equals(call.Name) &&
                            (encloses(parents[old.Syntax], scope) || encloses(scope, parents[old.Syntax])))
                        {
                            _cursorPosition = {item.SourceNode, item.Line, item.Column};
                            const auto& first = _flowSyntax[old.Syntax];
                            RelatedPosition related;
                            related.Declaration = first.SourceNode;
                            related.Line = first.Line;
                            related.Column = first.Column;
                            related.Message = Text("First declaration of node instance '");
                            related.Message.Append(call.Name);
                            related.Message.Append("' is here.");
                            _cursorPosition.Related.Add(related);
                            Text detail("'");
                            detail.Append(call.Name);
                            detail.Append("' in node '");
                            detail.Append(declaration.Name);
                            detail.Append("'. The name is already declared in this scope or an enclosing scope.");
                            return Fail("Duplicate node instance name: ", detail);
                        }
                calls.Add(call);
            }
            for (auto child : item.Children)
                if (!self(self, child, index))
                    return false;
        }
        return true;
    };
    if (!collect(collect, root, SIZE_MAX))
        return false;
    const size_t entry = _flowSyntax.Count();
    VEUtils::Array<FlowAccessNode> graph;
    graph.Resize(entry + 1);
    const auto edge = [&](size_t from, size_t to)
    {
        if (to == SIZE_MAX)
            return;
        graph[from].Next.Add(to);
        graph[to].Previous.Add(from);
    };
    const auto named = [&](const Text& name, size_t use) -> const FlowAccessCall*
    {
        for (size_t scope = parents[use]; scope != SIZE_MAX; scope = parents[scope])
            for (const auto& call : calls)
                if (parents[call.Syntax] == scope && call.Name.Length() && call.Name.Equals(name))
                    return &call;
        return nullptr;
    };
    const auto callAt = [&](size_t index) -> const FlowAccessCall*
    {
        for (const auto& call : calls)
            if (call.Syntax == index)
                return &call;
        return nullptr;
    };
    struct Wire
    {
        Text Source, Target;
        size_t Syntax = SIZE_MAX;
    };
    VEUtils::Array<Wire> wires;
    const auto identity = [&](size_t syntax) { return NumberName("node", syntax); };
    const auto describe = [&](const Text& key) -> Text
    {
        if (key.Length() > 6 && key.Substring(0, 6).Equals(Text("input.")))
            return DeclarationNames::Join(declaration.Name, key.Substring(6));
        if (key.Length() > 9 && key.Substring(0, 9).Equals(Text("boundary.")))
            return key.Substring(9);
        for (const auto& call : calls)
        {
            Text prefix = identity(call.Syntax);
            prefix.Append(".");
            if (key.Length() <= prefix.Length() || !key.Substring(0, prefix.Length()).Equals(prefix))
                continue;
            Text name;
            VEUtils::Array<Text> arguments;
            if (!FlowSplit(_flowSyntax[call.Syntax].Expression, name, arguments))
                return key;
            if (call.Name.Length())
            {
                Text label = call.Name;
                label.Append(" (");
                label.Append(name);
                label.Append(")");
                name = label;
            }
            else
                name.Append("()");
            return DeclarationNames::Join(name, key.Substring(prefix.Length()));
        }
        return key;
    };
    const auto connect = [&](const Text& source, const Text& target, size_t syntax) -> bool
    {
        if (source.IsEmpty())
            return true;
        for (const auto& wire : wires)
            if (wire.Source.Equals(source))
            {
                if (wire.Target.Equals(target))
                    return true;
                const auto& second = _flowSyntax[syntax];
                _cursorPosition = {second.SourceNode, second.Line, second.Column};
                Text message = describe(source);
                message.Append(" is already connected to ");
                message.Append(describe(wire.Target));
                message.Append("; cannot also connect to ");
                message.Append(describe(target));
                const auto& first = _flowSyntax[wire.Syntax];
                RelatedPosition related;
                related.Declaration = first.SourceNode;
                related.Line = first.Line;
                related.Column = first.Column;
                related.Message = Text("First connection from ");
                related.Message.Append(describe(source));
                related.Message.Append(" to ");
                related.Message.Append(describe(wire.Target));
                related.Message.Append(" is here.");
                _cursorPosition.Related.Add(related);
                return Fail("Exec output has more than one destination: ", message);
            }
        Wire wire;
        wire.Source = source;
        wire.Target = target;
        wire.Syntax = syntax;
        wires.Add(wire);
        return true;
    };
    const auto sourceKey = [&](const Text& expression, size_t use) -> Text
    {
        for (size_t p = 0; p < declaration.Pins.Count(); ++p)
        {
            const auto* pin = declaration.GetPin(p);
            if (pin->Flow == VariableDeclaration::Direction::In && FlowIsExec(pin->DeclaredType) &&
                pin->Name.Equals(expression))
            {
                Text key("input.");
                key.Append(expression);
                return key;
            }
        }
        if (declaration.NeedsImplicitExecutionPins() && expression.Equals(Text("execute")))
            return Text("input.execute");
        size_t dot = 0;
        while (dot < expression.Length() && expression[dot] != '.')
            ++dot;
        if (dot < expression.Length())
            if (const auto* visible = named(expression.Substring(0, dot), use))
            {
                const auto& call = *visible;
                Text prefix = call.Name;
                prefix.Append(".");
                if (expression.Length() <= prefix.Length() || !expression.Substring(0, prefix.Length()).Equals(prefix))
                    return Text();
                const auto member = expression.Substring(prefix.Length());
                if (!call.Pure && !call.Explicit && member.Equals(Text("then")))
                {
                    Text key = identity(call.Syntax);
                    key.Append(".then");
                    return key;
                }
                if (call.Declaration)
                    for (size_t p = 0; p < call.Declaration->Pins.Count(); ++p)
                    {
                        const auto* pin = call.Declaration->GetPin(p);
                        if (pin->Flow != VariableDeclaration::Direction::Out || !FlowIsExec(pin->DeclaredType))
                            continue;
                        Text array = pin->Name;
                        array.Append("[");
                        if (member.Equals(pin->Name) ||
                            (pin->DeclaredType.IsArray() && member.Length() > array.Length() &&
                             member.Substring(0, array.Length()).Equals(array)))
                        {
                            Text key = identity(call.Syntax);
                            key.Append(".");
                            key.Append(member);
                            return key;
                        }
                    }
            }
        return Text();
    };
    const auto destination = [&](const Text& expression, size_t use) -> Text
    {
        size_t dot = expression.Length();
        while (dot && expression[dot - 1] != '.')
            --dot;
        if (dot)
            if (const auto* call = named(expression.Substring(0, dot - 1), use))
            {
                Text key = identity(call->Syntax);
                key.Append(".");
                key.Append(expression.Substring(dot));
                return key;
            }
        Text key("boundary.");
        key.Append(expression);
        return key;
    };
    const auto wireScope = [&](auto&& self, size_t scope, Text current, bool definitions) -> bool
    {
        for (auto index : _flowSyntax[scope].Children)
        {
            const auto& item = _flowSyntax[index];
            _cursorPosition = {item.SourceNode, item.Line, item.Column};
            if (item.Type == FlowSyntax::Entry)
                continue;
            if (item.Type == FlowSyntax::Goto)
            {
                if (!connect(current, destination(item.Expression, index), index))
                    return false;
                current.Clear();
                continue;
            }
            if (item.Type == FlowSyntax::Return)
            {
                if (!connect(current, Text("boundary.return"), index))
                    return false;
                current.Clear();
                continue;
            }
            const auto* call = callAt(index);
            if (!call || call->Pure)
                continue;
            Text target = identity(index);
            target.Append(".exec");
            if (call->Explicit)
            {
                Text name;
                VEUtils::Array<Text> args;
                if (!FlowSplit(item.Expression, name, args))
                    return false;
                size_t argument = 0;
                if (call->Declaration)
                    for (size_t p = 0; p < call->Declaration->Pins.Count(); ++p)
                    {
                        const auto* pin = call->Declaration->GetPin(p);
                        if (pin->Flow != VariableDeclaration::Direction::In)
                            continue;
                        if (FlowIsExec(pin->DeclaredType))
                        {
                            if (argument < args.Count())
                            {
                                auto source = sourceKey(args[argument], index);
                                if (!source.IsEmpty())
                                {
                                    target = identity(index);
                                    target.Append(".");
                                    target.Append(pin->Name);
                                    if (!connect(source, target, index))
                                        return false;
                                    ++argument;
                                }
                            }
                        }
                        else if (argument < args.Count())
                            ++argument;
                    }
                if (item.Children.Count())
                    for (auto callback : _flowSyntax[item.Children[0]].Children)
                    {
                        const auto& branch = _flowSyntax[callback];
                        if (branch.Type != FlowSyntax::Entry || !branch.Children.Count())
                            continue;
                        Text output = identity(index);
                        output.Append(".");
                        output.Append(branch.Name);
                        if (!self(self, branch.Children[0], output, false))
                            return false;
                    }
                current.Clear();
            }
            else
            {
                if (!definitions && !connect(current, target, index))
                    return false;
                current = identity(index);
                current.Append(".then");
            }
        }
        return true;
    };
    bool namedEntries = false;
    for (auto index : _flowSyntax[root].Children)
        if (_flowSyntax[index].Type == FlowSyntax::Entry)
        {
            namedEntries = true;
            Text input("input.");
            input.Append(_flowSyntax[index].Name);
            if (!wireScope(wireScope, _flowSyntax[index].Children[0], input, false))
                return false;
        }
    if (!wireScope(
            wireScope, root, declaration.NeedsImplicitExecutionPins() ? Text("input.execute") : Text(), namedEntries))
        return false;
    VEUtils::Array<unsigned char> built;
    built.Resize(entry);
    VEUtils::Array<size_t> first;
    first.Resize(entry);
    const auto scopeGraph = [&](auto&& self, size_t scope, size_t after) -> size_t
    {
        if (built[scope])
            return first[scope];
        built[scope] = 1;
        first[scope] = after;
        const auto children = _flowSyntax[scope].Children;
        for (auto child : children)
            if (_flowSyntax[child].Type != FlowSyntax::Entry)
            {
                first[scope] = child;
                break;
            }
        size_t next = after;
        for (size_t n = children.Count(); n; --n)
        {
            const auto index = children[n - 1];
            const auto& item = _flowSyntax[index];
            if (item.Type == FlowSyntax::Entry)
                continue;
            if (item.Type == FlowSyntax::Goto)
            {
                size_t dot = item.Expression.Length();
                while (dot && item.Expression[dot - 1] != '.')
                    --dot;
                if (dot)
                {
                    if (const auto* target = named(item.Expression.Substring(0, dot - 1), index))
                        edge(index, target->Syntax);
                }
                else
                    for (auto child : _flowSyntax[root].Children)
                        if (_flowSyntax[child].Type == FlowSyntax::Entry &&
                            _flowSyntax[child].Name.Equals(item.Expression))
                            edge(index, self(self, _flowSyntax[child].Children[0], SIZE_MAX));
            }
            else if (item.Type != FlowSyntax::Return)
            {
                const auto* call = callAt(index);
                if (call && call->Explicit)
                {
                    if (item.Children.Count())
                        for (auto callback : _flowSyntax[item.Children[0]].Children)
                            if (_flowSyntax[callback].Type == FlowSyntax::Entry)
                                edge(index, self(self, _flowSyntax[callback].Children[0], SIZE_MAX));
                }
                else
                    edge(index, next);
            }
            next = index;
        }
        return next;
    };
    if (declaration.GetExecutionKind() == NodeDeclaration::ExecutionKind::Explicit)
    {
        bool hasEntries = false;
        for (auto child : _flowSyntax[root].Children)
            if (_flowSyntax[child].Type == FlowSyntax::Entry)
            {
                hasEntries = true;
                edge(entry, scopeGraph(scopeGraph, _flowSyntax[child].Children[0], SIZE_MAX));
            }
        // Top-level placements are graph definitions when named inputs have
        // bodies. Their callbacks still belong to the same control graph.
        if (hasEntries)
        {
            scopeGraph(scopeGraph, root, SIZE_MAX);
            for (const auto& call : calls)
                if (call.Pure)
                    graph[call.Syntax].Reachable = true;
        }
        else
            edge(entry, scopeGraph(scopeGraph, root, SIZE_MAX));
    }
    else
        edge(entry, scopeGraph(scopeGraph, root, SIZE_MAX));
    graph[entry].Reachable = true;
    bool changed = true;
    while (changed)
    {
        changed = false;
        for (size_t n = 0; n < graph.Count(); ++n)
            if (graph[n].Reachable)
                for (auto to : graph[n].Next)
                    if (!graph[to].Reachable)
                    {
                        graph[to].Reachable = true;
                        changed = true;
                    }
    }
    VEUtils::Array<VEUtils::Array<unsigned char>> dominates;
    dominates.Resize(graph.Count());
    for (size_t n = 0; n < graph.Count(); ++n)
        if (n == entry || belongs[n])
        {
            dominates[n].Resize(graph.Count());
            for (size_t p = 0; p < graph.Count(); ++p)
                dominates[n][p] = n == entry ? p == entry : graph[p].Reachable;
        }
    changed = true;
    while (changed)
    {
        changed = false;
        for (size_t n = 0; n < entry; ++n)
            if (graph[n].Reachable)
            {
                for (size_t p = 0; p < graph.Count(); ++p)
                {
                    bool value = n == p;
                    if (!value)
                    {
                        bool predecessor = false;
                        value = true;
                        for (auto from : graph[n].Previous)
                            if (graph[from].Reachable)
                            {
                                predecessor = true;
                                value = value && dominates[from][p];
                            }
                        value = value && predecessor;
                    }
                    if (bool(dominates[n][p]) != value)
                    {
                        dominates[n][p] = value;
                        changed = true;
                    }
                }
            }
    }
    VEUtils::Array<size_t> evaluating;
    const auto expression = [&](auto&& self, const Text& text, size_t use, bool transfer) -> bool
    {
        VEUtils::Array<Tokenizer::Token> tokens;
        for (const auto& token : Tokenizer::Tokenize(text))
            if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                tokens.Add(token);
        for (size_t n = 0; n < tokens.Count(); ++n)
        {
            if (n && tokens[n - 1].text.Equals(Text(".")))
                continue;
            const auto* call = named(tokens[n].text, use);
            if (!call)
                continue;
            const auto& item = _flowSyntax[call->Syntax];
            const VariableDeclaration* pin = nullptr;
            bool exec = false;
            if (n + 2 < tokens.Count() && tokens[n + 1].text.Equals(Text(".")))
            {
                const auto& member = tokens[n + 2].text;
                if (!call->Explicit && !call->Pure && (member.Equals(Text("exec")) || member.Equals(Text("then"))))
                    exec = true;
                if (call->Declaration)
                    for (size_t p = 0; p < call->Declaration->Pins.Count(); ++p)
                        if (call->Declaration->GetPin(p)->Name.Equals(member))
                            pin = call->Declaration->GetPin(p);
                if (pin)
                {
                    exec = FlowIsExec(pin->DeclaredType);
                    if (transfer)
                    {
                        if (!exec || pin->Flow != VariableDeclaration::Direction::In)
                            return Fail("Exec target must name a node input: ", text);
                        continue;
                    }
                    if (pin->Flow != VariableDeclaration::Direction::Out)
                        return Fail("Cannot read a node input pin: ", text);
                }
                else if (exec)
                {
                    if (transfer)
                    {
                        if (!member.Equals(Text("exec")))
                            return Fail("Exec target must name a node input: ", text);
                        continue;
                    }
                    if (!member.Equals(Text("then")))
                        return Fail("Cannot read a node input pin: ", text);
                }
                else if (call->Declaration)
                    return Fail("Node has no declared output pin: ", text);
            }
            else if (transfer)
                continue;
            else if (n + 1 < tokens.Count() && tokens[n + 1].text.Equals(Text("=")))
                continue;
            if (call->Pure)
            {
                for (auto active : evaluating)
                    if (active == call->Syntax)
                        return Fail("Cyclic pure data dependency: ", call->Name);
                evaluating.Add(call->Syntax);
                Text name;
                VEUtils::Array<Text> args;
                if (!FlowSplit(item.Expression, name, args))
                    return false;
                for (const auto& arg : args)
                    if (!self(self, arg, use, false))
                        return false;
                evaluating.RemoveAt(evaluating.Count() - 1);
            }
            else
            {
                if (call->Syntax == use || !dominates[use][call->Syntax])
                    return Fail(exec ? "Exec source node has not executed on every path: "
                                     : "Node output is read before execution on every path: ",
                                text);
                if (exec && call->Explicit && pin && pin->Flow == VariableDeclaration::Direction::Out)
                {
                    Text output = pin->Name;
                    if (n + 3 < tokens.Count() && tokens[n + 3].text.Equals(Text("[")))
                        for (size_t p = n + 3; p < tokens.Count(); ++p)
                        {
                            output.Append(tokens[p].text);
                            if (tokens[p].text.Equals(Text("]")))
                                break;
                        }
                    bool active = false;
                    if (item.Children.Count())
                        for (auto callback : _flowSyntax[item.Children[0]].Children)
                        {
                            const auto& branch = _flowSyntax[callback];
                            if (branch.Type != FlowSyntax::Entry || !branch.Name.Equals(output) ||
                                !branch.Children.Count())
                                continue;
                            const auto scope = branch.Children[0];
                            if (built[scope] && first[scope] != SIZE_MAX && dominates[use][first[scope]])
                                active = true;
                        }
                    if (!active)
                        return Fail("Exec output is not active on this path: ", text);
                }
            }
        }
        return true;
    };
    for (auto n : order)
    {
        if (!belongs[n])
            continue;
        const auto& item = _flowSyntax[n];
        if (item.Type != FlowSyntax::Call && item.Type != FlowSyntax::Goto && item.Type != FlowSyntax::Return &&
            item.Type != FlowSyntax::Local)
            continue;
        // A plain local block declares storage, not an exec node. Explicit-flow
        // macros can share these locals between their named entry scopes.
        if (item.Type == FlowSyntax::Local)
        {
            bool initializes = false;
            for (const auto& token : Tokenizer::Tokenize(item.Expression))
                initializes = initializes || token.text.Equals(Text("=")) || token.text.Equals(Text("("));
            if (!initializes)
                continue;
        }
        const auto* call = callAt(n);
        if (call && call->Pure)
            continue;
        _cursorPosition = {item.SourceNode, item.Line, item.Column};
        if (!graph[n].Reachable)
        {
            // Named placements may have their input connected with goto;
            // an unconnected placement is allowed, executable statements are not.
            if (call && call->Name.Length())
                continue;
            return Fail("Unreachable statement has no incoming exec connection: ",
                        item.Type == FlowSyntax::Return ? Text("return") : item.Expression);
        }
        if (item.Type == FlowSyntax::Call)
        {
            Text name;
            VEUtils::Array<Text> args;
            if (!FlowSplit(item.Expression, name, args))
                return false;
            for (const auto& arg : args)
                if (!expression(expression, arg, n, false))
                    return false;
        }
        else if (item.Type == FlowSyntax::Local && !expression(expression, item.Expression, n, false))
            return false;
        else if (item.Type == FlowSyntax::Goto && !expression(expression, item.Expression, n, true))
            return false;
    }
    return true;
}

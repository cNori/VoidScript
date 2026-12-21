#include "Internal/LoweringBuilder.h"
#include "ExternalSignature.h"

auto NodeLowerer::Builder::Dependency(const NodeDeclaration* node) -> void
{
    for (const auto* old : _dependencies)
        if (old == node)
            return;
    _dependencies.Add(node);
}

auto NodeLowerer::Builder::ImmediateValue(const Text& value) const -> bool
{
    if (Immediate(value))
        return true;
    for (const auto& binding : _bindings)
        if (binding.Operand.Equals(value) && binding.Constant)
            return true;
    return false;
}

auto NodeLowerer::Builder::Fail(const char* message, const Text& detail) -> bool
{
    if (!_failurePosition.Declaration)
    {
        _failurePosition = _cursorPosition;
        // A child can report an error inside a specialization owned by an ancestor.
        // Retain those anchors before either builder or its body cache is destroyed.
        for (const Builder* builder = this; builder; builder = builder->_parent)
        {
            for (const auto& owner : builder->_program.DeclarationOwners)
                _failurePosition.GeneratedOwners.Add(owner);
            for (const auto& owner : builder->_bodies.DeclarationOwners)
                _failurePosition.GeneratedOwners.Add(owner);
        }
    }
    const auto original = [&](const IContainer* declaration) -> const IContainer*
    {
        for (const Builder* builder = this; builder; builder = builder->_parent)
        {
            for (const auto& placement : builder->_flowPlacements)
                if (placement.Declaration == declaration && placement.Original)
                    return placement.Original;
            if (&builder->_root == declaration && builder->_sourceRoot)
                return builder->_sourceRoot;
        }
        return declaration;
    };
    if (!_failurePosition.SourceDeclaration)
        _failurePosition.SourceDeclaration = original(_failurePosition.Declaration);
    for (auto& related : _failurePosition.Related)
        if (!related.SourceDeclaration)
            related.SourceDeclaration = original(related.Declaration);
    _error.Assign(message);
    _error.Append(detail.CStr());
    return false;
}

auto NodeLowerer::Builder::Emit(const char* instruction, const AssemblyProgram::Origin& origin) -> void
{
    Text source(instruction);
    I op;
    if (!op.TryParshe(source))
    {
        _error.Assign("Cannot construct lowered instruction: ");
        _error.Append(instruction);
        return;
    }
    _program.Code.Add(static_cast<I&&>(op));
    _program.Origins.Add(origin);
}

auto NodeLowerer::Builder::EmitLabel(const Text& label, const AssemblyProgram::Origin& origin) -> void
{
    Text text = label;
    text.Append(":");
    Emit(text.CStr(), origin);
}

auto NodeLowerer::Builder::BuildSourceFlow() -> bool
{
    struct RestoreScope
    {
        const NodeDeclaration*& Value;
        const NodeDeclaration* Original;
        ~RestoreScope()
        {
            Value = Original;
        }
    } restore{_sourceRoot, _sourceRoot};
    const auto syntax = FlowParse(_root);
    if (syntax == SIZE_MAX)
        return false;
    FlowEnvironment environment;
    environment.Values = _bindings;
    environment.Scope = _sourceRoot;
    environment.Expansions.Add(_sourceRoot);
    environment.Return = FlowFresh();
    _flowEnvironments.Add(environment);
    const bool explicitFlow = _root.GetExecutionKind() == NodeDeclaration::ExecutionKind::Explicit;
    if (explicitFlow)
    {
        for (size_t p = 0; p < _root.Pins.Count(); ++p)
        {
            const auto* pin = _root.GetPin(p);
            if (!FlowIsExec(pin->DeclaredType))
                continue;
            FlowExec exec;
            exec.Name = exec.Pin = pin->Name;
            exec.Shape = pin->DeclaredType.ArrayShape;
            exec.Boundary = true;
            exec.Label = pin->Name;
            exec.Type = pin->Flow == VariableDeclaration::Direction::In ? FlowExec::Input : FlowExec::Output;
            FlowExecValue(0, exec);
            if (pin->Flow == VariableDeclaration::Direction::In)
                _program.Entries.Add(pin->Name);
            else
                _program.ExecOutputs.Add(pin->Name);
        }
    }
    else
    {
        FlowExec exec;
        exec.Boundary = true;
        exec.Name = Text("execute");
        exec.Label = Text("__vs_entry");
        exec.Type = FlowExec::Input;
        FlowExecValue(0, exec);
        _program.Entries.Add(exec.Label);
        FlowExec output;
        output.Boundary = true;
        output.Name = output.Pin = Text("then");
        output.Type = FlowExec::Output;
        FlowExecValue(0, output);
    }
    AssemblyProgram::Origin origin;
    origin.Node = _root.Name;
    const auto rootReturn = environment.Return;
    if (explicitFlow)
    {
        for (size_t e = 0; e < _program.Entries.Count(); ++e)
        {
            const auto entry = _program.Entries[e];
            EmitLabel(entry, origin);
            size_t body = SIZE_MAX;
            for (auto child : _flowSyntax[syntax].Children)
                if (_flowSyntax[child].Type == FlowSyntax::Entry && _flowSyntax[child].Name.Equals(entry))
                    body = _flowSyntax[child].Children[0];
            if (body == SIZE_MAX)
            {
                if (!FlowScope(syntax, 0, rootReturn))
                    return false;
            }
            else
            {
                if (!e && !FlowScope(syntax, 0, rootReturn, true))
                    return false;
                FlowJump(FlowBlock(body, 0, rootReturn), origin);
            }
        }
    }
    else
    {
        EmitLabel(Text("__vs_entry"), origin);
        if (!FlowScope(syntax, 0, rootReturn))
            return false;
    }
    for (size_t i = 0; i < _flowTasks.Count(); ++i)
    {
        const auto task = _flowTasks[i];
        EmitLabel(task.Label, origin);
        if (task.Type == FlowTask::Block)
        {
            if (!FlowScope(task.Syntax, task.Environment, task.After))
                return false;
            continue;
        }
        const auto call = _flowPlacements[task.Instance];
        if (task.Type == FlowTask::Callback)
        {
            const auto body = FlowCallbackSyntax(task.Instance, task.Pin);
            if (body == SIZE_MAX)
            {
                FlowJump(task.After, origin);
                continue;
            }
            const auto scope = FlowClone(call.Environment);
            if (!FlowScope(body, scope, task.After))
                return false;
            continue;
        }
        if (call.Declaration->NeedsImplicitExecutionPins())
        {
            FlowActivate(call.Environment);
            Text ignored;
            const auto& source = _flowSyntax[call.Syntax];
            _cursorPosition = {source.SourceNode, source.Line, source.Column};
            if (!SourceCall(source.Expression, call.Name, false, ignored))
                return false;
            FlowSave(call.Environment);
            FlowJump(task.After, origin);
            continue;
        }
        bool primary = true;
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
        primary = task.Pin.Equals(first);
        if ((primary || call.MacroEnvironment == SIZE_MAX) && !FlowPrepareValues(task.Instance, call.Environment))
            return false;
        if (call.Declaration->Type == NodeDeclaration::Assembly)
        {
            if (!FlowAsm(task))
                return false;
        }
        else if (call.Declaration->Type == NodeDeclaration::Macro || call.Declaration->Type == NodeDeclaration::Node)
        {
            if (!FlowMacro(task))
                return false;
        }
        else
            return Fail("An event has no body to bind as an explicit control node.");
    }
    EmitLabel(rootReturn, origin);
    Emit("ret;", origin);
    return !_error.Length();
}

auto NodeLowerer::Builder::Build(AssemblyProgram& output, Text& error) -> bool
{
    if (_root.HasErrors())
        Fail("Cannot lower a declaration with parse errors.");
    else if ((_root.Type == NodeDeclaration::Assembly || _root.Type == NodeDeclaration::Macro) &&
             !_root.HasValidExecutionPins())
        Fail("Invalid explicit execution signature.");
    else if (ExternalSignature::IsCpp(_root))
        Fail("Native C++ declarations have no VoidAssembly body to lower.");
    else if (_root.Type == NodeDeclaration::Event)
        Fail("Event signatures have no body to lower.");
    else if (_root.IsAutomaticAccessor)
        Fail("Bind automatic property backing storage before lowering.");
    else if (!SetupSlots())
    {
    }
    else if (_root.Type == NodeDeclaration::Assembly)
    {
        AssemblyProgram assembly;
        if (ReadAsm(_root, Text(), assembly))
        {
            _program.Code = static_cast<decltype(assembly.Code)&&>(assembly.Code);
            _program.Origins = static_cast<decltype(assembly.Origins)&&>(assembly.Origins);
            for (auto& op : _program.Code)
                if (op.Kind != I::Label)
                    for (size_t p = 0; p < op.Paramiters.Count(); ++p)
                    {
                        // Callable and exec-label identities are not data operands.
                        if ((op.Kind == I::Call && p == 0) ||
                            ((op.Kind == I::Jump && p + 1 == op.Paramiters.Count()) || op.Kind == I::Link))
                            continue;
                        auto& param = op.Paramiters[p];
                        for (const auto& binding : _bindings)
                            if (param.ParamiterText.Equals(binding.Name))
                            {
                                param.ParamiterText = binding.Operand;
                                break;
                            }
                    }
            if (_root.GetExecutionKind() == NodeDeclaration::ExecutionKind::Explicit)
            {
                for (size_t i = 0; i < _root.Pins.Count(); ++i)
                {
                    const auto* pin = _root.GetPin(i);
                    if (!pin || !pin->DeclaredType.Name.Equals(Text("exec")))
                        continue;
                    if (pin->Flow == VariableDeclaration::Direction::In)
                    {
                        if (pin->DeclaredType.IsArray())
                        {
                            Fail("Specialize exec input arrays before lowering.");
                            break;
                        }
                        _program.Entries.Add(pin->Name);
                    }
                    else
                        _program.ExecOutputs.Add(pin->Name);
                }
            }
            else
            {
                Text entry("__vs_entry");
                for (;;)
                {
                    bool collision = false;
                    for (const auto& op : _program.Code)
                        if (op.Kind == I::Label && op.Paramiters[0].ParamiterText.Equals(entry))
                            collision = true;
                    if (!collision)
                        break;
                    entry.Append("_");
                }
                AssemblyProgram initial;
                initial.Name = _program.Name;
                // Prepend through fresh arrays, preserving instruction origins.
                I label;
                Text text = entry;
                text.Append(":");
                label.TryParshe(text);
                initial.Code.Add(label);
                AssemblyProgram::Origin origin;
                origin.Node = _root.Name;
                initial.Origins.Add(origin);
                for (size_t i = 0; i < _program.Code.Count(); ++i)
                {
                    initial.Code.Add(_program.Code[i]);
                    initial.Origins.Add(_program.Origins[i]);
                }
                _program.Code = static_cast<decltype(initial.Code)&&>(initial.Code);
                _program.Origins = static_cast<decltype(initial.Origins)&&>(initial.Origins);
                _program.Entries.Add(entry);
            }
        }
    }
    else if (_root.HasUnboundBody)
    {
        BuildSourceFlow();
    }
    else if (_root.GetExecutionKind() == NodeDeclaration::ExecutionKind::Explicit)
        Fail("Bind the root's explicit exec graph before lowering.");
    else
    {
        AssemblyProgram::Origin origin;
        origin.Node = _root.Name;
        const Text entry("__vs_entry");
        _program.Entries.Add(entry);
        EmitLabel(entry, origin);
        const auto initialize = [&](const VariableDeclaration& local) -> bool
        {
            if (!local.HasDefault || !local.Default)
                return true;
            const auto type =
                _symbols ? FunctionLookup(*_symbols, _sourceRoot).ResolveType(local.DeclaredType) : local.DeclaredType;
            if (type.Type == TypeInfo::Kind::Bit ||
                ((local.Default->IsArray || local.Default->IsGroup) &&
                 (type.IsArray() || type.Format || type.Type == TypeInfo::Kind::Struct)))
                return true; // Initialized by the typed composite slot, as in FlowLocals.
            Text value;
            if (!Operand(Tokens(local.Default->Tokens), local, value))
                return false;
            for (const auto& binding : _bindings)
                if (binding.Name.Equals(local.Name))
                    CopyValue(value, binding.Operand, origin);
            return !_error.Length();
        };
        for (size_t i = 0; i < _root.Fields.Count() && !_error.Length(); ++i)
            if (const auto* local = _root.GetField(i))
                if (local->Type == VariableDeclaration::Kind::Local)
                    initialize(*local);
        for (const auto& local : _root.Locals)
            if (!_error.Length())
                initialize(local);
        VEUtils::Array<unsigned char> states;
        for (size_t i = 0; i < _root.Instances.Count(); ++i)
            states.Add(0);
        const auto pure = [&](size_t index) -> bool
        {
            const auto& instance = _root.Instances[index];
            if (!instance || !instance->Node ||
                instance->Node->GetExecutionKind() != NodeDeclaration::ExecutionKind::Pure)
                return false;
            for (const auto& pin : instance->Pins)
            {
                const auto* declaration = pin.GetDeclaration();
                if (declaration && declaration->Flow == VariableDeclaration::Direction::In &&
                    declaration->IsReference && !declaration->IsConst)
                    return false;
            }
            return true;
        };
        const auto emit = [&](auto&& self, size_t index, size_t limit) -> bool
        {
            if (states[index] == 2)
                return true;
            const auto& instance = _root.Instances[index];
            if (!instance)
            {
                states[index] = 2;
                return true;
            }
            if (!instance->Node)
                return Fail("Unbound node instance.");
            if (states[index] == 1)
                return Fail("Cyclic pure data dependency: ", instance->Name);
            states[index] = 1;
            for (const auto& pin : instance->Pins)
            {
                const auto* declaration = pin.GetDeclaration();
                if (!declaration || declaration->Flow != VariableDeclaration::Direction::In)
                    continue;
                Text expression;
                for (const auto& token : Tokenizer::Tokenize(pin.Expression))
                    if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                        expression.Append(token.text.CStr());
                for (size_t dependency = 0; dependency < _root.Instances.Count(); ++dependency)
                {
                    const auto& source = _root.Instances[dependency];
                    if (!source || !source->Name.Length())
                        continue;
                    const auto& name = source->Name;
                    if (expression.Length() <= name.Length() || expression[name.Length()] != '.' ||
                        memcmp(expression.CStr(), name.CStr(), name.Length()))
                        continue;
                    if (states[dependency] == 2)
                        break;
                    if (!pure(dependency) || dependency >= limit)
                        return Fail("Data dependency crosses an exec/effect boundary: ", name);
                    if (!self(self, dependency, limit))
                        return false;
                    break;
                }
            }
            if (!Inline(*instance, index))
                return false;
            states[index] = 2;
            return true;
        };
        for (size_t i = 0; i < _root.Instances.Count() && !_error.Length(); ++i)
        {
            size_t limit = i + 1;
            while (limit < _root.Instances.Count() && pure(limit))
                ++limit;
            if (!emit(emit, i, limit))
                break;
        }
        if (!_error.Length())
            Emit("ret;", origin);
    }
    for (size_t i = 0; i < _bodies.Code.Count(); ++i)
    {
        _program.Code.Add(_bodies.Code[i]);
        _program.Origins.Add(_bodies.Origins[i]);
    }
    if (_root.NeedsImplicitExecutionPins() && !_program.ExecOutputs.Count())
        _program.ExecOutputs.Add(Text("then"));
    if (_error.Length())
    {
        error = _error;
        return false;
    }
    _program.SourceDependencies = _dependencies;
    output = static_cast<AssemblyProgram&&>(_program);
    return true;
}

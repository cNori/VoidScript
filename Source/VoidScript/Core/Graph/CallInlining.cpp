#include "Internal/LoweringBuilder.h"
#include "WildcardSpecializer.h"
#include "ExternalSignature.h"

auto NodeLowerer::Builder::InlineGraph(const NodeInstance& instance,
                                       const Text& prefix,
                                       const VEUtils::Array<Argument>& arguments,
                                       bool& handled) -> bool
{
    handled = false;
    const auto& node = *instance.Node;
    Dependency(instance.OriginalDeclaration ? instance.OriginalDeclaration : &node);
    if (ExternalSignature::IsCpp(node) || (node.Type != NodeDeclaration::Node && node.Type != NodeDeclaration::Macro))
        return true;
    // A graph value input invokes user Copy and destroys its temporary on
    // return. Scalar register remapping cannot implement that ownership.
    // Keep the real call boundary, where both backends apply the lifecycle.
    bool keepCall = false;
    if (node.Type == NodeDeclaration::Node && _symbols)
        for (size_t n = 0; n < node.InputPins.Count(); ++n)
        {
            const auto* pin = node.GetInputPin(n);
            if (pin && !pin->IsReference && !pin->DeclaredType.Name.Equals(Text("exec")))
            {
                const auto type = FunctionLookup(*_symbols, &node).ResolveType(pin->DeclaredType);
                if (type.Type == TypeInfo::Kind::Graph && !type.IsArray() && !type.Format)
                    keepCall = true;
            }
        }
    // Native lifecycle declarations are not empty script functions. Their
    // generated C++ member supplies construction/finalization semantics.
    for (const auto& section : node.Attributes)
        for (const auto& attribute : section.Attributes)
            if (attribute.Name.Equals(Text("NativeCppConstructor")) ||
                attribute.Name.Equals(Text("NativeCppCopyConstructor")) ||
                attribute.Name.Equals(Text("NativeCppDestructor")))
                return true;
    for (const Builder* parent = this; parent; parent = parent->_parent)
        if (parent->_sourceRoot == (instance.OriginalDeclaration ? instance.OriginalDeclaration : &node))
            return Fail("Recursive node activation cannot be lowered: ", node.Name);
    const IContainer* owner =
        _symbols
            ? NodeLowerer::FindOwner(*_symbols, instance.OriginalDeclaration ? *instance.OriginalDeclaration : node)
            : nullptr;
    if (!owner && _owner)
        for (const auto& member : _owner->Declarations)
            if (member.Get() == &node)
                owner = _owner;
    // Ordinary this-method calls already have a typed direct-call boundary.
    // Keep it for impure nodes instead of duplicating whole command dispatchers
    // at every button/keyboard call site. Pure values and macro exec scopes inline.
    if (node.Type == NodeDeclaration::Node && !node.IsPure && node.NeedsImplicitExecutionPins() && owner &&
        owner->GetKind() == IContainer::ContainerKind::Graph && _program.ReceiverType.Length() &&
        _program.Owner.Equals(QualifiedContainer(_symbols, *owner)))
        keepCall = true;
    Specialization specialization;
    for (const auto& pin : instance.Pins)
        if (pin.HasArrayCount && pin.GetDeclaration())
        {
            ArrayCount count;
            count.Pin = pin.GetDeclaration()->Name;
            count.Count = pin.ArrayCount;
            specialization.ArrayCounts.Add(count);
        }
    AssemblyProgram body;
    Text error, qualified;
    // Only immutable source declarations without call-site specialization
    // share generated bodies. Every placement still receives fresh pins,
    // bindings, labels and storage below. The cache dies with this build.
    const bool cacheable = ActiveCache && ActiveCache->Symbols == _symbols && !specialization.ArrayCounts.Count() &&
                           (!instance.OriginalDeclaration || instance.OriginalDeclaration == &node) && _symbols &&
                           FunctionLookup::CachedQualified(*_symbols, node, qualified);
    size_t cached = SIZE_MAX;
    if (cacheable)
        for (size_t n = 0; n < ActiveCache->Bodies.Count(); ++n)
            if (ActiveCache->Bodies[n].Declaration == &node)
            {
                cached = n;
                break;
            }
    Dependency(instance.OriginalDeclaration ? instance.OriginalDeclaration : &node);
    if (cached != SIZE_MAX)
    {
        const auto& entry = ActiveCache->Bodies[cached];
        // Inlining a cached subtree must enforce the same ancestor guard
        // as walking all of its children, including indirect recursion.
        for (const auto* dependency : entry.Dependencies)
        {
            for (const Builder* parent = this; parent; parent = parent->_parent)
                if (parent->_sourceRoot == dependency)
                    return Fail("Recursive node activation cannot be lowered: ", dependency->Name);
            Dependency(dependency);
        }
        body = entry.Body;
    }
    else
    {
        Builder child(node, owner, &specialization, this, _symbols, instance.OriginalDeclaration);
        if (!child.Build(body, error))
        {
            _failurePosition = child._failurePosition;
            RelatedPosition related;
            related.Declaration = _cursorPosition.Declaration;
            related.Line = _cursorPosition.Line;
            related.Column = _cursorPosition.Column;
            related.Message = Text("While lowering call to '");
            related.Message.Append(
                QualifiedContainer(_symbols, instance.OriginalDeclaration ? *instance.OriginalDeclaration : node));
            related.Message.Append("' here.");
            _failurePosition.Related.Add(related);
            // Preserve the actual error; represent the call chain as located notes.
            return Fail("", error);
        }
        // Resolve nested pure link exits before redirecting this node's ret.
        if (!AssemblyOptimizer::ExpandLinks(body, error))
            return Fail("Cannot expand nested node links: ", error);
        for (const auto* dependency : child._dependencies)
            Dependency(dependency);
        if (cacheable)
        {
            CachedBody entry;
            entry.Declaration = &node;
            entry.Body = body;
            entry.Dependencies = child._dependencies;
            ActiveCache->Bodies.Add(static_cast<CachedBody&&>(entry));
        }
    }
    // Build/check the body first so retaining a call cannot bypass recursion validation.
    if (keepCall)
        return true;
    for (const auto& generated : body.DeclarationOwners)
        _program.DeclarationOwners.Add(generated);
    for (const auto& field : body.Fields)
        if (field.IsGlobal)
        {
            bool found = false;
            for (const auto& existing : _program.Fields)
                if (existing.Declaration == field.Declaration)
                    found = true;
            if (!found)
                _program.Fields.Add(field);
        }
    if (!body.Code.Count() || body.Code[0].Kind != I::Label)
        return Fail("Node body has no entry: ", node.Name);
    struct Remap
    {
        Text From, To;
    };
    VEUtils::Array<Remap> remap;
    for (const auto& slot : body.Slots)
    {
        Remap binding;
        binding.From = slot.Name;
        const Argument* argument = nullptr;
        if (slot.IsInput || slot.IsOutput)
            for (const auto& value : arguments)
                if (value.Name.Equals(slot.SourceName))
                    argument = &value;
        if ((slot.IsInput || slot.IsOutput) && !argument)
            return Fail("Inline parameter has no argument: ", slot.SourceName);
        if (argument && (slot.IsOutput || slot.IsReference))
            binding.To = argument->Operand;
        else
        {
            auto local = slot;
            local.Name = prefix;
            local.Name.Append("_");
            local.Name.Append(slot.Name.CStr());
            local.SourceName = instance.Name;
            local.SourceName.Append(".");
            local.SourceName.Append(slot.SourceName.CStr());
            local.IsInput = local.IsOutput = false;
            binding.To = local.Name;
            _program.Slots.Add(local);
            if (argument)
            {
                AssemblyProgram::Origin origin;
                origin.Node = node.Name;
                origin.Instance = instance.Name;
                CopyValue(argument->Operand, binding.To, origin);
            }
        }
        remap.Add(binding);
    }
    for (const auto& callback : body.Callbacks)
    {
        auto copy = callback;
        copy.Symbol = prefix;
        copy.Symbol.Append("_");
        copy.Symbol.Append(callback.Symbol);
        remap.Add({callback.Symbol, copy.Symbol});
        _program.Callbacks.Add(copy);
    }
    for (const auto& callee : body.Callees)
    {
        bool known = false;
        for (const auto& old : _program.Callees)
            if (old.Declaration == callee.Declaration && old.Symbol.Equals(callee.Symbol))
                known = true;
        if (!known)
            _program.Callees.Add(callee);
    }
    // A node placement owns its parameter bindings and label namespace.
    // Pure placements link; implicit exec placements transfer to their entry.
    for (const auto& instruction : body.Code)
        if (instruction.Kind == I::Label)
        {
            Remap binding;
            binding.From = instruction.Paramiters[0].ParamiterText;
            binding.To = prefix;
            binding.To.Append("_label_");
            binding.To.Append(binding.From.CStr());
            remap.Add(binding);
        }
    if (node.Type == NodeDeclaration::Macro && instance.Receiver.Length())
    {
        Remap receiver;
        receiver.From = Text("this");
        receiver.To = instance.Receiver;
        remap.Add(receiver);
    }
    AssemblyNameIndex renamed(remap.Count());
    for (size_t n = 0; n < remap.Count(); ++n)
        renamed.Add(remap[n].From, n);
    const auto mapped = [&](const Text& from) -> Text
    {
        const size_t exact = renamed.Find(from);
        if (exact != SIZE_MAX)
            return remap[exact].To;
        // Preserve first-match prefix semantics, including nested .Data and
        // record members, without scanning every label/slot for each operand.
        size_t match = SIZE_MAX;
        for (size_t n = 1; n < from.Length(); ++n)
            if (from[n] == '.')
            {
                const size_t candidate = renamed.Find(from.Substring(0, n));
                if (candidate < match)
                    match = candidate;
            }
        if (match == SIZE_MAX)
            return from;
        Text value = remap[match].To;
        value.Append(from.Substring(remap[match].From.Length()).CStr());
        return value;
    };
    const bool pure = node.GetExecutionKind() == NodeDeclaration::ExecutionKind::Pure;
    const Text entry = mapped(body.Code[0].Paramiters[0].ParamiterText);
    Text continuation = prefix;
    continuation.Append("_then");
    AssemblyProgram::Origin callOrigin;
    callOrigin.Node = node.Name;
    callOrigin.Instance = instance.Name;
    Text dispatch(pure ? "link " : "jump ");
    dispatch.Append(entry.CStr());
    dispatch.Append(";");
    Emit(dispatch.CStr(), callOrigin);
    EmitLabel(continuation, callOrigin);
    for (size_t i = 0; i < body.Code.Count(); ++i)
    {
        auto instruction = body.Code[i];
        for (size_t p = instruction.Kind == I::Call ? 1 : 0; p < instruction.Paramiters.Count(); ++p)
            instruction.Paramiters[p].ParamiterText = mapped(instruction.Paramiters[p].ParamiterText);
        if (!pure && instruction.Kind == I::Return)
        {
            instruction.Kind = I::Jump;
            I::Paramiter target;
            target.ParamiterText = continuation;
            instruction.Paramiters.Add(target);
        }
        auto origin = body.Origins[i];
        Text path = instance.Name;
        if (origin.Instance.Length())
        {
            path.Append(".");
            path.Append(origin.Instance.CStr());
        }
        origin.Instance = path;
        _bodies.Code.Add(instruction);
        _bodies.Origins.Add(origin);
    }
    _program.PureInlines += body.PureInlines + (pure ? 1 : 0);
    handled = true;
    return true;
}

auto NodeLowerer::Builder::Inline(const NodeInstance& instance, size_t index) -> bool
{
    const auto& node = *instance.Node;
    Dependency(instance.OriginalDeclaration ? instance.OriginalDeclaration : &node);
    const auto* declaring =
        _symbols
            ? NodeLowerer::FindOwner(*_symbols, instance.OriginalDeclaration ? *instance.OriginalDeclaration : node)
            : _owner;
    if (declaring && declaring->GetKind() == IContainer::ContainerKind::Graph && !instance.Receiver.Length() &&
        (!_program.ReceiverType.Length() || !_program.Owner.Equals(QualifiedContainer(_symbols, *declaring))))
        return Fail("Graph member requires an explicit instance: ", node.Name);
    Text contractError;
    if (!ExternalSignature::Validate(instance.OriginalDeclaration ? *instance.OriginalDeclaration : node,
                                     contractError))
        return Fail("", contractError);
    bool generic = false;
    for (size_t p = 0; p < node.Pins.Count(); ++p)
        if (node.GetPin(p)->DeclaredType.IsWildcard())
            generic = true;
    if (generic && !instance.ErasedWildcardCall)
    {
        WildcardSpecializer::Bindings types;
        for (const auto& pin : instance.Pins)
            if (pin.GetDeclaration() && pin.GetDeclaration()->DeclaredType.IsWildcard())
                types.Add(pin.Wildcard);
        const auto specialized = WildcardSpecializer::Generate(node, types);
        if (!specialized.Success)
            return Fail("Cannot specialize node instance: ", specialized.Error);
        if (specialized.NeedsRuntimeDispatch)
            return Fail("Runtime Wildcard dispatch is not defined by the current VoidAssembly rules: ", node.Name);
        _program.DeclarationOwners.Add(specialized.Declaration);
        NodeInstance concrete;
        concrete.Bind(static_cast<NodeDeclaration*>(specialized.Declaration.Get()));
        concrete.Name = instance.Name;
        concrete.CallName = instance.CallName;
        concrete.Receiver = instance.Receiver;
        concrete.Attributes = instance.Attributes;
        concrete.OriginalDeclaration = instance.OriginalDeclaration ? instance.OriginalDeclaration : &node;
        concrete.ErasedWildcardCall = WildcardSpecializer::CanRunErased(*concrete.Node);
        for (size_t p = 0; p < instance.Pins.Count(); ++p)
        {
            concrete.Pins[p].Expression = instance.Pins[p].Expression;
            concrete.Pins[p].Attributes = instance.Pins[p].Attributes;
            concrete.Pins[p].HasArrayCount = instance.Pins[p].HasArrayCount;
            concrete.Pins[p].ArrayCount = instance.Pins[p].ArrayCount;
        }
        return Inline(concrete, index);
    }
    if (!node.HasValidExecutionPins())
        return Fail("Invalid execution pins in ", node.Name);
    if (node.GetExecutionKind() == NodeDeclaration::ExecutionKind::Explicit)
        return Fail("Bind explicit exec/callback connections before lowering instance: ", instance.Name);
    VEUtils::Array<Argument> arguments;
    VEUtils::Array<Binding> outputs;
    for (size_t p = 0; p < instance.Pins.Count(); ++p)
    {
        const auto* declaration = instance.Pins[p].GetDeclaration();
        if (!declaration || p >= node.Pins.Count() || node.Pins[p].Get() != declaration)
            return Fail("Stale instance pins in ", instance.Name);
        if (declaration->DeclaredType.IsWildcard() && !instance.ErasedWildcardCall)
            return Fail("Specialize Wildcard before lowering: ", declaration->Name);
        Argument argument;
        argument.Name = declaration->Name;
        for (const auto& previous : arguments)
            if (previous.Name.Equals(argument.Name))
                return Fail("Duplicate bound parameter: ", argument.Name);
        if (declaration->Flow == VariableDeclaration::Direction::In)
        {
            Text expression = instance.Pins[p].Expression;
            if (!expression.Length() && declaration->HasDefault && declaration->Default)
                expression = Tokens(declaration->Default->Tokens);
            if (!Operand(expression,
                         *declaration,
                         argument.Operand,
                         instance.OriginalDeclaration ? instance.OriginalDeclaration : &node))
                return false;
        }
        else
        {
            if (declaration->IsReference && !ExternalSignature::IsCpp(node))
                return Fail("Bind reference-return alias before lowering: ", declaration->Name);
            Text display = instance.Name;
            display.Append(".");
            display.Append(declaration->Name.CStr());
            argument.Operand = Slot(*declaration,
                                    display,
                                    false,
                                    false,
                                    instance.OriginalDeclaration ? instance.OriginalDeclaration : &node);
            argument.Output = true;
            Binding output;
            output.Name = display;
            output.Operand = argument.Operand;
            output.Type = declaration->DeclaredType;
            outputs.Add(static_cast<Binding&&>(output));
        }
        arguments.Add(static_cast<Argument&&>(argument));
    }
    if (instance.Pins.Count() != node.Pins.Count())
        return Fail("Stale instance pin count in ", instance.Name);
    const auto prefix = NumberName("__vs_node", index);
    AssemblyProgram::Origin origin;
    origin.Node = node.Name;
    origin.Instance = instance.Name.Length() ? instance.Name : prefix;
    Text entry = prefix;
    entry.Append("_entry");
    bool inlineAssembly = node.Type == NodeDeclaration::Assembly && !instance.Receiver.Length() &&
                          node.CompilerValueOperation == IContainer::ValueOperation::None &&
                          !(declaring && declaring->GetKind() == IContainer::ContainerKind::Graph);
    AssemblyProgram assembly;
    if (inlineAssembly)
    {
        if (!ReadAsm(node, origin.Instance, assembly)) return false;
        // A call-bearing ASM body keeps its declared frame and resolved callees.
        for (const auto& instruction : assembly.Code)
            if (instruction.Kind == I::Call)
                inlineAssembly = false;
        // A declared parameter has real addressable storage at a call boundary.
        // Inlining its address into a scalar register temporary cannot preserve that ABI.
        for (size_t p = 0; p < node.Pins.Count(); ++p)
        {
            Text address = node.GetPin(p)->Name;
            address.Append(".Data");
            for (const auto& instruction : assembly.Code)
                for (const auto& operand : instruction.Paramiters)
                    if (operand.ParamiterText.Equals(address)) inlineAssembly = false;
        }
    }
    if (inlineAssembly)
    {
        for (size_t p = 0; p < node.Pins.Count(); ++p)
        {
            const auto* formal = node.GetPin(p);
            if (formal->Flow == VariableDeclaration::Direction::In && !formal->IsReference &&
                (formal->DeclaredType.Format || formal->DeclaredType.IsArray()))
                return Fail(
                    "Inline ASM aggregate inputs require '&'; use an explicit value-copy function boundary for: ",
                    formal->Name);
        }
        // Taking an input's address must retain its by-value copy, including
        // literal arguments. Addressed outputs remain actual memory slots.
        for (size_t p = 0; p < arguments.Count(); ++p)
        {
            const auto* formal = node.GetPin(p);
            bool addressed = false;
            Text suffix = formal->Name;
            suffix.Append(".Data");
            for (const auto& op : assembly.Code)
                for (const auto& parameter : op.Paramiters)
                    if (parameter.ParamiterText.Equals(suffix))
                        addressed = true;
            if (addressed && formal->Flow == VariableDeclaration::Direction::In && !formal->IsReference)
            {
                Text display = prefix;
                display.Append("_address_");
                display.Append(formal->Name.CStr());
                const Text local = Slot(*formal,
                                        display,
                                        false,
                                        false,
                                        instance.OriginalDeclaration ? instance.OriginalDeclaration : &node);
                _program.Slots[_program.Slots.Count() - 1].IsReadOnly = false;
                _program.Slots[_program.Slots.Count() - 1].IsAddressTaken = true;
                CopyValue(arguments[p].Operand, local, origin);
                arguments[p].Operand = local;
            }
        }

        const IContainer* assemblyOwner =
            _symbols
                ? NodeLowerer::FindOwner(*_symbols, instance.OriginalDeclaration ? *instance.OriginalDeclaration : node)
                : _owner;
        if (assemblyOwner && assemblyOwner->GetKind() == IContainer::ContainerKind::Library)
        {
            const Text owner = QualifiedContainer(_symbols, *assemblyOwner);
            for (size_t f = 0; f < assemblyOwner->Fields.Count(); ++f)
            {
                const auto* field = assemblyOwner->GetField(f);
                bool shadowed = false;
                for (const auto& argument : arguments)
                    if (argument.Name.Equals(field->Name))
                        shadowed = true;
                const Text symbol = AssemblyProgram::GlobalName(owner, field->Name);
                if (!shadowed)
                    for (auto& op : assembly.Code)
                        if (op.Kind != I::Label)
                            for (size_t p = 0; p < op.Paramiters.Count(); ++p)
                                if (!(op.Kind == I::Call && p == 0) &&
                                    !(op.Kind == I::Jump && p + 1 == op.Paramiters.Count()) && op.Kind != I::Link)
                                {
                                    auto& text = op.Paramiters[p].ParamiterText;
                                    if (text.Equals(field->Name))
                                        text = symbol;
                                    else if (text.Length() > field->Name.Length() &&
                                             (text[field->Name.Length()] == '.' || text[field->Name.Length()] == '[') &&
                                             text.Substring(0, field->Name.Length()).Equals(field->Name))
                                    {
                                        Text mapped = symbol;
                                        mapped.Append(text.Substring(field->Name.Length()));
                                        text = static_cast<Text&&>(mapped);
                                    }
                                }
                bool found = false;
                for (const auto& existing : _program.Fields)
                    if (existing.Declaration == field)
                        found = true;
                if (!found)
                {
                    AssemblyProgram::Field global;
                    global.Name = symbol;
                    global.Owner = owner;
                    global.IsGlobal = true;
                    global.Type = FunctionLookup(*_symbols, assemblyOwner).ResolveType(field->DeclaredType);
                    global.IsReadOnly = field->IsConst;
                    global.Declaration = field;
                    _program.Fields.Add(global);
                }
            }
        }
        if (!assembly.Code.Count() || (assembly.Code[assembly.Code.Count() - 1].Kind != I::Return &&
                                       assembly.Code[assembly.Code.Count() - 1].Kind != I::Trap))
            return Fail("Missing ret at end of inline ASM body: ", node.Name);
        const bool pure = node.GetExecutionKind() == NodeDeclaration::ExecutionKind::Pure;
        Text continuation = prefix;
        continuation.Append("_then");
        Text dispatch(pure ? "link " : "jump ");
        dispatch.Append(entry.CStr());
        dispatch.Append(";");
        Emit(dispatch.CStr(), origin);
        EmitLabel(continuation, origin);
        I entryLabel;
        Text entryText = entry;
        entryText.Append(":");
        entryLabel.TryParshe(entryText);
        _bodies.Code.Add(entryLabel);
        _bodies.Origins.Add(origin);
        for (size_t i = 0; i < assembly.Code.Count(); ++i)
        {
            auto op = assembly.Code[i];
            bool immediateLoad = false;
            if (op.Kind == I::Call)
                return Fail("Bind/expand nested ASM calls before inlining: ", node.Name);
            if (!pure && op.Kind == I::Return)
            {
                op.Kind = I::Jump;
                I::Paramiter destination;
                destination.ParamiterText = continuation;
                op.Paramiters.Add(destination);
            }
            for (size_t p = 0; p < op.Paramiters.Count(); ++p)
            {
                auto& value = op.Paramiters[p].ParamiterText;
                bool label = false;
                for (const auto& candidate : assembly.Code)
                    if (candidate.Kind == I::Label && candidate.Paramiters[0].ParamiterText.Equals(value))
                    {
                        Text renamed = prefix;
                        renamed.Append("_label_");
                        renamed.Append(value.CStr());
                        value = static_cast<Text&&>(renamed);
                        label = true;
                        break;
                    }
                if (!label)
                    for (const auto& argument : arguments)
                    {
                        if (argument.Name.Equals(value))
                        {
                            if (op.Kind == I::Load && p == 1 && ImmediateValue(argument.Operand))
                                immediateLoad = true;
                            value = argument.Operand;
                            break;
                        }
                        if (value.Length() > argument.Name.Length() &&
                            (value[argument.Name.Length()] == '.' || value[argument.Name.Length()] == '[') &&
                            value.Substring(0, argument.Name.Length()).Equals(argument.Name))
                        {
                            Text member = argument.Operand;
                            member.Append(value.Substring(argument.Name.Length()).CStr());
                            value = member;
                            break;
                        }
                    }
            }
            // A formal input can bind either storage or an immediate. Only
            // storage is addressable; immediate specialization is a move.
            if (immediateLoad)
                op.Kind = I::Move;
            auto& output = _bodies;
            output.Code.Add(static_cast<I&&>(op));
            output.Origins.Add(assembly.Origins[i]);
        }
    }
    else
    {
        bool handled = false;
        if (node.LiteralBaseField.IsEmpty() && (!instance.Receiver.Length() || node.Type == NodeDeclaration::Macro) &&
            !InlineGraph(instance, prefix, arguments, handled))
            return false;
        if (!handled)
        {
            Text symbol;
            for (const auto& callee : _program.Callees)
                if (callee.Declaration == &node)
                    symbol = callee.Symbol;
            if (!symbol.Length())
            {
                AssemblyProgram::Callee callee;
                callee.Declaration = &node;
                callee.TargetDeclaration = instance.OriginalDeclaration ? instance.OriginalDeclaration : &node;
                callee.Symbol = QualifiedContainer(_symbols, *callee.TargetDeclaration);
                callee.DisplayName = callee.Symbol;
                callee.IsPure = node.IsPure;
                const auto* calleeOwner =
                    _symbols ? NodeLowerer::FindOwner(*_symbols, *callee.TargetDeclaration) : _owner;
                if (calleeOwner && calleeOwner->GetKind() == IContainer::ContainerKind::Graph &&
                    node.CompilerValueOperation == IContainer::ValueOperation::None)
                {
                    callee.Owner = QualifiedContainer(_symbols, *calleeOwner);
                    callee.HasReceiver = true;
                    if (!instance.Receiver.Length() &&
                        (!_program.ReceiverType.Length() || !_program.Owner.Equals(callee.Owner)))
                        return Fail("Graph member requires an explicit instance: ", callee.DisplayName);
                }
                symbol = callee.Symbol;
                _program.Callees.Add(static_cast<AssemblyProgram::Callee&&>(callee));
            }
            Text call("call ");
            call.Append(symbol.CStr());
            for (const auto& callee : _program.Callees)
                if (callee.Symbol.Equals(symbol) && callee.Declaration == &node && callee.HasReceiver)
                {
                    call.Append(", ");
                    call.Append(instance.Receiver.Length() ? instance.Receiver.CStr() : "this");
                }
            for (const auto& argument : arguments)
            {
                call.Append(", ");
                call.Append(argument.Operand.CStr());
            }
            call.Append(";");
            Emit(call.CStr(), origin);
            if (_program.Code.Count())
            {
                auto& target = _program.Code[_program.Code.Count() - 1].Paramiters[0];
                target.CallableDeclaration = &node;
                target.ResolvedText = symbol;
            }
        }
    }
    for (const auto& output : outputs)
        if (instance.Name.Length() && !AddBinding(output.Name, output.Operand, output.Type, false))
            return false;
    return !_error.Length();
}

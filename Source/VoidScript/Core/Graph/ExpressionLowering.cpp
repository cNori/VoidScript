#include "Internal/LoweringBuilder.h"
#include "../Runtime/CompositeInitializer.h"
#include "WildcardSpecializer.h"
#include "ExternalSignature.h"
#include "../Text/SourceModel.h"

auto NodeLowerer::Builder::BlueprintPath(Text& path) -> bool
{
    if (!_symbols || !_hasBlueprintMembers || !strchr(path.CStr(), '.'))
        return true;
    for (size_t pass = 0; pass < 32; ++pass)
    {
        const Binding* root = nullptr;
        for (const auto& binding : _bindings)
            if (path.Length() > binding.Name.Length() && path[binding.Name.Length()] == '.' &&
                path.Substring(0, binding.Name.Length()).Equals(binding.Name))
                if (!root || binding.Name.Length() > root->Name.Length())
                    root = &binding;
        if (!root)
            return true;
        const auto type = FunctionLookup(*_symbols, _sourceRoot).ResolveType(root->Type);
        if (!type.SymbolId || type.Type != TypeInfo::Kind::Graph)
            return true;
        const auto* owner = reinterpret_cast<const IContainer*>(type.SymbolId);
        bool changed = false;
        for (const auto& alias : owner->BlueprintMembers)
        {
            Text prefix = root->Name;
            prefix.Append(".");
            prefix.Append(alias.Name);
            prefix.Append(".");
            if (path.Length() <= prefix.Length() || !path.Substring(0, prefix.Length()).Equals(prefix))
                continue;
            size_t end = prefix.Length();
            while (end < path.Length() && path[end] != '.' && path[end] != '[')
                ++end;
            Text replaced = root->Name;
            replaced.Append(".");
            replaced.Append(alias.Prefix);
            replaced.Append(path.Substring(prefix.Length(), end - prefix.Length()));
            replaced.Append(alias.Suffix);
            replaced.Append(path.Substring(end));
            path = replaced;
            changed = true;
            break;
        }
        if (!changed)
            return true;
    }
    return Fail("Recursive blueprint member path: ", path);
}

auto NodeLowerer::Builder::SourceValue(const Text& expression, Text& value, FunctionLookup::Argument& type) -> bool
{
    Text normalized;
    for (const auto& token : Tokenizer::Tokenize(expression))
        if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
            normalized.Append(token.text.CStr());
    // Text literals are readonly array values, just like field initializers.
    // Materialize typed storage once so references/count captures use the
    // existing array path instead of inventing an instruction operand kind.
    const auto textTokens = Tokenizer::Tokenize(expression);
    VEUtils::Array<Tokenizer::Token> literalTokens;
    for (const auto& token : textTokens)
        if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
            literalTokens.Add(token);
    const size_t textIndex =
        literalTokens.Count() == 2 && literalTokens[0].kind == Tokenizer::Token::Identifier ? 1 : 0;
    if (textIndex < literalTokens.Count() && literalTokens[textIndex].kind == Tokenizer::Token::String &&
        literalTokens.Count() == textIndex + 1)
    {
        for (const auto& binding : _bindings)
            if (binding.Name.Equals(normalized))
            {
                value = normalized;
                type.Type = binding.Type;
                type.IsLValue = true;
                type.IsReadOnly = true;
                return true;
            }
        const bool wide = textIndex && literalTokens[0].text.Equals(Text("u"));
        if (textIndex && !wide && !literalTokens[0].text.Equals(Text("u8")))
            return Fail("Unknown text literal prefix: ", literalTokens[0].text);
        Text declaration(wide ? "const char16[count] __text = " : "const char8[count] __text = ");
        declaration.Append(expression);
        declaration.Append(";");
        Source::Anchor anchor;
        Text error;
        if (!SourceModel::CreateMember(declaration, anchor, error))
            return Fail("Cannot materialize text literal: ", error);
        auto* field = static_cast<VariableDeclaration*>(anchor.Get());
        field->Type = VariableDeclaration::Kind::Local;
        VariableDeclaration::Value decoded;
        const VariableDeclaration::Value* output = nullptr;
        if (!CompositeInitializer::NormalizeText(field->DeclaredType, field->Default.Get(), decoded, output, error))
            return Fail("Invalid text literal: ", error);
        auto normalizedValue =
            VEUtils::SharedObject<VariableDeclaration::Value>(new VariableDeclaration::Value(*output));
        normalizedValue->Tokens = field->Default->Tokens;
        field->Default = normalizedValue;
        _program.DeclarationOwners.Add(anchor);
        const auto storage = Slot(*field, Text("text literal"), false, false, _sourceRoot);
        value = normalized;
        type.Type = field->DeclaredType;
        type.IsLValue = true;
        type.IsReadOnly = true;
        return AddBinding(normalized, storage, type.Type, false);
    }
    if (!BlueprintPath(normalized))
        return false;
    bool lazy = false;
    if (!FlowPureValue(normalized, value, type, lazy))
        return false;
    if (lazy)
        return true;
    if (strchr(normalized.CStr(), '('))
    {
        if (!SourceCall(normalized, Text(), true, value))
            return false;
        for (const auto& binding : _bindings)
            if (binding.Name.Equals(value))
            {
                type.Type = binding.Type;
                type.IsLValue = !binding.Constant;
                type.IsReadOnly = !binding.Writable;
                return true;
            }
        return Fail("Nested call output has no typed binding: ", value);
    }
    for (const auto& binding : _bindings)
        if (binding.Name.Equals(normalized))
        {
            value = normalized;
            type.Type = binding.Type;
            type.IsLValue = !binding.Constant;
            type.IsReadOnly = !binding.Writable;
            return true;
        }
    if (_symbols)
    {
        const auto callbacks = FunctionLookup(*_symbols, _sourceRoot).Collect(normalized.CStr());
        if (callbacks.Count() == 1 && callbacks[0].GetNode()->Type != NodeDeclaration::Event)
        {
            const auto* target = callbacks[0].GetNode();
            const auto* owner = NodeLowerer::FindOwner(*_symbols, *target);
            if (!owner || (owner->GetKind() != IContainer::ContainerKind::Library &&
                           owner->GetKind() != IContainer::ContainerKind::Graph))
                return Fail("Native delegate callback requires a library or graph node: ", normalized);
            if (owner->GetKind() == IContainer::ContainerKind::Graph && !_program.ReceiverType.Length())
                return Fail("Bind instance callbacks inside their graph constructor/node: ", normalized);

            AssemblyProgram::Callback callback;
            callback.Symbol = NumberName("__vs_callback", _program.Callbacks.Count());
            callback.Name = target->Name;
            callback.Owner = callbacks[0].QualifiedName.Substring(
                0, callbacks[0].QualifiedName.Length() - target->Name.Length() - 1);
            callback.Declaration = target;
            if (owner->GetKind() == IContainer::ContainerKind::Graph)
                callback.Receiver = Text("this");
            _program.Callbacks.Add(callback);
            value = callback.Symbol;
            type.Type = TypeInfo::FromName("Event");
            type.IsLValue = true;
            type.IsReadOnly = true;
            return AddBinding(value, value, type.Type, false);
        }
    }
    // A literal has no storage or scope dependencies. Infer its type using
    // the same parser as VASM without manufacturing a probe function.
    if (AssemblyValidator::TryLiteralType(normalized, type.Type))
    {
        type.IsLValue = false;
        type.IsReadOnly = true;
        value = normalized;
        return true;
    }
    // A structural path retains the lexical binding of its root field.
    bool mappedStorage = false;
    for (const auto& binding : _bindings)
        if (normalized.Length() > binding.Name.Length() &&
            (normalized[binding.Name.Length()] == '.' || normalized[binding.Name.Length()] == '[') &&
            normalized.Substring(0, binding.Name.Length()).Equals(binding.Name))
        {
            Text mapped = binding.Operand;
            mapped.Append(normalized.Substring(binding.Name.Length()));
            normalized = static_cast<Text&&>(mapped);
            mappedStorage = true;
            break;
        }
    if (strchr(normalized.CStr(), '['))
    {
        Text expanded;
        size_t at = 0;
        while (at < normalized.Length())
        {
            if (normalized[at] != '[')
            {
                expanded.Append(normalized.CStr() + at, 1);
                ++at;
                continue;
            }
            expanded.Append("[");
            size_t end = at + 1;
            while (end < normalized.Length() && normalized[end] != ']')
                ++end;
            const auto index = normalized.Substring(at + 1, end - at - 1);
            bool found = false;
            for (const auto& binding : _bindings)
                if (binding.Name.Equals(index))
                {
                    expanded.Append(binding.Operand);
                    found = true;
                    break;
                }
            if (!found)
                expanded.Append(index);
            if (end < normalized.Length())
                expanded.Append("]");
            at = end + 1;
        }
        normalized = static_cast<Text&&>(expanded);
    }
    for (const auto& binding : _bindings)
        if (binding.Name.Equals(normalized))
        {
            value = binding.Operand;
            type.Type = binding.Type;
            type.IsLValue = !binding.Constant;
            type.IsReadOnly = !binding.Writable;
            return true;
        }
    // Use the canonical operand resolver for literals and qualified fields.
    AssemblyProgram probe;
    // Value resolution needs declarations, not a deep copy of every
    // instruction already emitted into the growing function.
    probe.Owner = _program.Owner;
    probe.ReceiverType = _program.ReceiverType;
    if (mappedStorage)
    {
        probe.Slots = _program.Slots;
        for (auto& slot : probe.Slots)
            slot.SourceName.Clear();
        probe.Parameters = _program.Parameters;
    }
    probe.Fields = _program.Fields;
    probe.Callees = _program.Callees;
    probe.Callbacks = _program.Callbacks;
    probe.ExecOutputs = _program.ExecOutputs;
    probe.Constants = _program.Constants;
    Text statement(Immediate(normalized) ? "move r99," : "load r99,");
    statement.Append(normalized.CStr());
    statement.Append(";");
    I op;
    if (!op.TryParshe(statement))
        return Fail("Invalid input expression: ", normalized);
    probe.Code.Add(op);
    probe.Origins.Add({});
    AssemblyValidator::Context context;
    context.Symbols = _symbols;
    context.Owner = _owner;
    context.Scope = _sourceRoot;
    auto result = AssemblyValidator::Resolve(probe, context);
    if (result.Success)
    {
        if (probe.Code[0].Paramiters[1].Operand == I::OperandKind::Value)
            probe.Code[0].Kind = I::Move;
        result = AssemblyValidator::Validate(probe, context);
    }
    if (!result.Success)
    {
        Text detail = normalized;
        detail.Append(" - ");
        detail.Append(result.Failure.Message.CStr());
        if (_symbols)
        {
            FunctionLookup::CompilationScope scope(*_symbols);
            const IContainer* declaration = nullptr; size_t matches = 0;
            if (FunctionLookup::CachedContainer(*_symbols,normalized,_sourceRoot,declaration,matches) &&
                matches == 1 && declaration && declaration->GetKind() == IContainer::ContainerKind::Library)
                return Fail("Library is a static scope and cannot be passed as a value: ",normalized);
        }
        return Fail("Cannot resolve high-level value: ", detail);
    }
    const auto& operand = probe.Code[0].Paramiters[1];
    type.Type = operand.DefincionType;
    type.IsLValue = operand.Operand == I::OperandKind::Variable;
    type.IsReadOnly = operand.IsReadOnly;
    if ((type.IsLValue || operand.Operand == I::OperandKind::Value) &&
        !AddBinding(normalized,
                    normalized,
                    type.Type,
                    type.IsLValue && !type.IsReadOnly,
                    operand.Operand == I::OperandKind::Value))
        return false;
    value = normalized;
    return true;
}

auto NodeLowerer::Builder::SourceCall(const Text& expression, const Text& requestedName, bool wantValue, Text& value)
    -> bool
{
    if (!_symbols)
        return Fail("High-level calls require the source symbol catalogue.");
    VEUtils::Array<Tokenizer::Token> tokens;
    for (const auto& token : Tokenizer::Tokenize(expression))
        if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
            tokens.Add(token);
    size_t open = 0;
    Text name;
    while (open < tokens.Count() && !tokens[open].text.Equals(Text("(")))
        name.Append(tokens[open++].text.CStr());
    if (!name.Length() || open == tokens.Count())
        return Fail("Expected a node call: ", expression);
    if (!BlueprintPath(name))
        return false;
    FunctionLookup::Arguments types;
    VEUtils::Array<Text> arguments;
    Text argument;
    int depth = 0;
    size_t close = open;
    for (size_t i = open + 1; i < tokens.Count(); ++i)
    {
        const auto& token = tokens[i].text;
        if (!depth && (token.Equals(Text(",")) || token.Equals(Text(")"))))
        {
            if (argument.Length())
            {
                Text bound;
                FunctionLookup::Argument type;
                if (!SourceValue(argument, bound, type))
                    return false;
                arguments.Add(bound);
                types.Add(type);
                argument.Clear();
            }
            else if (token.Equals(Text(",")))
                return Fail("Missing call argument: ", name);
            if (token.Equals(Text(")")))
            {
                close = i;
                break;
            }
            continue;
        }
        if (token.Equals(Text("(")) || token.Equals(Text("[")))
            ++depth;
        else if (token.Equals(Text(")")) || token.Equals(Text("]")))
            --depth;
        argument.Append(token.CStr());
    }
    if (close == open)
        return Fail("Unclosed node call: ", name);
    Text member, memberPath;
    if (close + 1 < tokens.Count())
    {
        if (close + 2 >= tokens.Count() || !tokens[close + 1].text.Equals(Text(".")))
            return Fail("Unsupported call suffix: ", expression);
        member = tokens[close + 2].text;
        for (size_t i = close + 3; i < tokens.Count(); ++i)
            memberPath.Append(tokens[i].text);
    }
    Text receiver;
    // A property accessor belongs to the property scope, while its receiver
    // is the enclosing graph instance (v.XY.get(), not a graph named v.XY).
    size_t accessorDot = name.Length();
    while (accessorDot && name[accessorDot - 1] != '.')
        --accessorDot;
    const auto accessor = name.Substring(accessorDot);
    if (accessorDot && (accessor.Equals(Text("get")) || accessor.Equals(Text("set"))))
    {
        const auto path = name.Substring(0, accessorDot - 1);
        size_t propertyDot = path.Length();
        while (propertyDot && path[propertyDot - 1] != '.')
            --propertyDot;
        if (propertyDot)
        {
            const auto object = path.Substring(0, propertyDot - 1), property = path.Substring(propertyDot);
            for (const auto& binding : _bindings)
                if (binding.Name.Equals(object))
                {
                    const auto type = FunctionLookup(*_symbols, _sourceRoot).ResolveType(binding.Type);
                    if ((type.Type != TypeInfo::Kind::Graph && type.Type != TypeInfo::Kind::Struct) || !type.SymbolId)
                        break;
                    const auto* owner = reinterpret_cast<const IContainer*>(type.SymbolId);
                    bool found = false, accessorReceiver = type.Type == TypeInfo::Kind::Graph;
                    for (const auto& item : owner->Properties)
                    {
                        const auto* declared = static_cast<const PropertyDeclaration*>(item.Get());
                        if (declared->Name.Equals(property))
                        {
                            found = true;
                            const auto* declaration = accessor.Equals(Text("get")) ? declared->GetGetter() : declared->GetSetter();
                            accessorReceiver = accessorReceiver || (declaration && declaration->GetPin(0) && declaration->GetPin(0)->Name.Equals(Text("this")));
                        }
                    }
                    if (!found)
                        break;
                    if (!binding.Writable && accessorReceiver && (type.Type == TypeInfo::Kind::Graph || accessor.Equals(Text("set"))))
                        return Fail("Property access requires a mutable receiver: ", object);
                    if (type.Type == TypeInfo::Kind::Struct && accessorReceiver)
                    {
                        decltype(arguments) withReceiver; withReceiver.Add(object);
                        for (const auto& supplied : arguments) withReceiver.Add(supplied);
                        arguments = static_cast<decltype(arguments)&&>(withReceiver);
                        decltype(types) withType;
                        FunctionLookup::Argument first; first.Type = type; first.IsLValue = true; first.IsReadOnly = !binding.Writable;
                        withType.Add(first);
                        for (const auto& supplied : types) withType.Add(supplied);
                        types = static_cast<decltype(types)&&>(withType);
                    }
                    else if (type.Type == TypeInfo::Kind::Graph) receiver = binding.Operand;
                    name = type.Name;
                    name.Append(".");
                    name.Append(property);
                    name.Append(".");
                    name.Append(accessor);
                    break;
                }
        }
    }
    size_t memberDot = name.Length();
    while (memberDot && name[memberDot - 1] != '.')
        --memberDot;
    if (memberDot)
    {
        const Text base = name.Substring(0, memberDot - 1);
        for (const auto& binding : _bindings)
            if (binding.Name.Equals(base))
            {
                auto type = FunctionLookup(*_symbols, _sourceRoot).ResolveType(binding.Type);
                if (type.Type != TypeInfo::Kind::Graph)
                {
                    Text qualified = type.Name;
                    qualified.Append(".");
                    qualified.Append(name.Substring(memberDot));
                    const auto members = FunctionLookup(*_symbols, _sourceRoot).Collect(qualified.CStr());
                    bool instanceMember = false;
                    for (const auto& candidate : members)
                        if (candidate.GetNode()->Pins.Count() &&
                            candidate.GetNode()->GetPin(0)->Name.Equals(Text("this")))
                            instanceMember = true;
                    if (!instanceMember)
                        break;
                    decltype(arguments) withReceiver;
                    withReceiver.Add(binding.Name);
                    for (const auto& supplied : arguments)
                        withReceiver.Add(supplied);
                    arguments = static_cast<decltype(arguments)&&>(withReceiver);
                    decltype(types) withType;
                    FunctionLookup::Argument first;
                    first.Type = type;
                    first.IsLValue = true;
                    first.IsReadOnly = !binding.Writable;
                    withType.Add(first);
                    for (const auto& supplied : types)
                        withType.Add(supplied);
                    types = static_cast<decltype(types)&&>(withType);
                    name = qualified;
                    break;
                }
                if (!binding.Writable)
                    return Fail("Graph instance member access requires a mutable receiver: ", base);
                receiver = binding.Operand;
                Text qualified = type.Name;
                qualified.Append(".");
                qualified.Append(name.Substring(memberDot).CStr());
                name = qualified;
                break;
            }
    }
    FunctionLookup lookup(*_symbols, _sourceRoot);
    auto result = lookup.Resolve(name.CStr(), types);
    if (result.State != FunctionLookup::Status::Found)
    {
        Text detail = name;
        detail.Append("\nArguments: ");
        for (size_t n = 0; n < types.Count(); ++n)
        {
            if (n)
                detail.Append(", ");
            detail.Append(arguments[n]);
            detail.Append(" : ");
            detail.Append(types[n].Type.Name);
            detail.Append(types[n].Type.ArrayShape);
            detail.Append(types[n].IsLValue ? (types[n].IsReadOnly ? " [read-only storage]" : " [writable storage]")
                                            : " [value]");
        }
        for (const auto& candidate : result.Named)
        {
            detail.Append("\nCandidate: ");
            detail.Append(candidate.QualifiedName);
            detail.Append("(");
            const auto* declaration = candidate.GetNode();
            bool comma = false;
            for (size_t p = 0; p < declaration->Pins.Count(); ++p)
            {
                const auto* pin = declaration->GetPin(p);
                if (pin->DeclaredType.Name.Equals(Text("exec")))
                    continue;
                if (comma)
                    detail.Append(", ");
                comma = true;
                detail.Append(pin->Flow == VariableDeclaration::Direction::Out ? "out " : "in ");
                if (pin->IsConst)
                    detail.Append("const ");
                detail.Append(pin->DeclaredType.Name);
                detail.Append(pin->DeclaredType.ArrayShape);
                if (pin->IsReference)
                    detail.Append("&");
                detail.Append(" ");
                detail.Append(pin->Name);
            }
            detail.Append(")");
        }
        return Fail("No unique typed high-level overload: ", detail);
    }
    const auto* node = result.Match.GetNode();
    for (const auto& section : node->Attributes)
        for (const auto& attribute : section.Attributes)
            if (attribute.Name.Equals(Text("NativeCallback")))
            {
                Text expected;
                for (const auto& token : attribute.Arguments)
                    if (token.kind == Tokenizer::Token::String && token.text.Length() >= 2)
                        expected = token.text.Substring(1, token.text.Length() - 2);
                const size_t callbackArgument = node->GetInputPin(0) && node->GetInputPin(0)->IsReference &&
                    (node->GetInputPin(0)->Name.Equals(Text("this")) || node->GetInputPin(0)->Name.Equals(Text("nativeThis"))) ? 1 : 0;
                if (arguments.Count() != callbackArgument + 1)
                    return Fail("Native delegate binding requires one event target.");
                const AssemblyProgram::Callback* callback = nullptr;
                for (const auto& item : _program.Callbacks)
                    if (item.Symbol.Equals(arguments[callbackArgument]))
                        callback = &item;
                if (!callback || !callback->Declaration)
                    return Fail("Native delegate binding requires a named node/event target, not a raw address.");
                Source contract;
                Text schema("event __callback("); schema.Append(expected); schema.Append(");");
                contract.Parshe(schema);
                const auto* declaration = contract.Anchors.Count() == 1 ? dynamic_cast<const NodeDeclaration*>(contract.Anchors[0].Get()) : nullptr;
                if (contract.HasErrors() || !declaration) return Fail("Invalid native callback contract: ",expected);
                if (declaration->Pins.Count() != callback->Declaration->Pins.Count())
                    return Fail("Native callback parameter count mismatch; expected ",expected);
                for (size_t n = 0; n < declaration->Pins.Count(); ++n)
                {
                    const auto* required = declaration->GetPin(n);
                    const auto* actual = callback->Declaration->GetPin(n);
                    const auto requiredType = FunctionLookup(*_symbols,_sourceRoot).ResolveType(required->DeclaredType);
                    const auto actualType = FunctionLookup(*_symbols,callback->Declaration).ResolveType(actual->DeclaredType);
                    const bool sameType = requiredType.Type == actualType.Type &&
                        (requiredType.NativeSymbol && actualType.NativeSymbol ? requiredType.NativeSymbol == actualType.NativeSymbol : requiredType.Name.Equals(actualType.Name));
                    if (!sameType || actual->Flow != VariableDeclaration::Direction::In ||
                        actual->IsReference != required->IsReference || (required->IsReference && actual->IsConst != required->IsConst) ||
                        !requiredType.ArrayShape.Equals(actualType.ArrayShape))
                        return Fail("Native callback signature mismatch; expected ",expected);
                }
            }
    Text contractError;
    if (!ExternalSignature::Validate(*node, contractError))
        return Fail("", contractError);
    if (node->GetExecutionKind() == NodeDeclaration::ExecutionKind::Explicit)
        return Fail("Bind explicit exec/callback connections for call: ", name);
    if (wantValue && node->GetExecutionKind() != NodeDeclaration::ExecutionKind::Pure)
        return Fail("Capture impure calls explicitly before reading their outputs: ", name);
    Source::Anchor generatedOwner;
    if (result.Arrays.Count())
    {
        Text error;
        generatedOwner = FunctionLookup::SpecializeArrays(*node, result.Arrays, error);
        if (!generatedOwner)
            return Fail("Cannot specialize array call: ", error);
        node = static_cast<NodeDeclaration*>(generatedOwner.Get());
        _program.DeclarationOwners.Add(generatedOwner);
    }
    bool generic = false;
    for (size_t p = 0; p < node->Pins.Count(); ++p)
        if (node->GetPin(p)->DeclaredType.IsWildcard())
            generic = true;
    if (generic && !node->IsClosedTemplateInstance)
    {
        const auto specialized = WildcardSpecializer::Generate(*node, result.Wildcards);
        if (!specialized.Success)
            return Fail("Cannot specialize node: ", specialized.Error);
        if (specialized.NeedsRuntimeDispatch)
            return Fail("Runtime Wildcard dispatch is not defined by the current VoidAssembly rules: ", name);
        generatedOwner = specialized.Declaration;
        node = static_cast<NodeDeclaration*>(generatedOwner.Get());
        _program.DeclarationOwners.Add(generatedOwner);
    }
    NodeInstance instance;
    instance.Bind(const_cast<NodeDeclaration*>(node));
    instance.OriginalDeclaration = (generic || result.Arrays.Count()) ? result.Match.GetNode() : nullptr;
    instance.CallName = result.Match.QualifiedName;
    instance.Receiver = receiver;
    instance.ErasedWildcardCall = node->IsClosedTemplateInstance || WildcardSpecializer::CanRunErased(*node);
    instance.Name = requestedName.Length() ? requestedName : NumberName("__vs_source", _sourceInstance++);
    size_t input = 0, outputs = 0;
    const VariableDeclaration* selected = nullptr;
    for (auto& pin : instance.Pins)
    {
        const auto* declaration = pin.GetDeclaration();
        if (declaration->Flow == VariableDeclaration::Direction::In)
        {
            if (input < arguments.Count())
                pin.Expression = arguments[input++];
        }
        else
        {
            ++outputs;
            if (member.Length() ? declaration->Name.Equals(member) : true)
                selected = declaration;
        }
    }
    if (wantValue && ((!member.Length() && outputs != 1) || !selected))
        return Fail("Select exactly one declared output from call: ", name);
    const size_t index = _root.Instances.Count() + _sourceInstance++;
    if (!Inline(instance, index))
        return false;
    if (outputs == 1 && selected && requestedName.Length())
    {
        Text full = instance.Name;
        full.Append(".");
        full.Append(selected->Name.CStr());
        for (size_t b = 0; b < _bindings.Count(); ++b)
            if (_bindings[b].Name.Equals(full))
            {
                const bool storage = node->Name.Equals(Text("Make")) && !selected->IsConst;
                if (storage)
                    _bindings[b].Writable = true;
                const auto binding = _bindings[b];
                if (!AddBinding(instance.Name, binding.Operand, binding.Type, storage))
                    return false;
                break;
            }
    }
    if (wantValue)
    {
        value = instance.Name;
        value.Append(".");
        value.Append(selected->Name.CStr());
        if (memberPath.Length())
        {
            value.Append(memberPath);
            Text resolved;
            FunctionLookup::Argument resolvedType;
            if (!SourceValue(value, resolved, resolvedType))
                return false;
            value = resolved;
        }
    }
    return true;
}

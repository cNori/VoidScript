#include "Internal/LoweringBuilder.h"
#include "../ASM/MemoryLayout.h"

auto NodeLowerer::Builder::CopyValue(const Text& source, const Text& target, const AssemblyProgram::Origin& origin)
    -> void
{
    Text line(ImmediateValue(source) ? "move r0, " : "load r0, ");
    line.Append(source.CStr());
    line.Append(";");
    Emit(line.CStr(), origin);
    line.Assign("store r0, ");
    line.Append(target.CStr());
    line.Append(";");
    Emit(line.CStr(), origin);
}

auto NodeLowerer::Builder::Slot(const VariableDeclaration& declaration,
                                const Text& display,
                                bool input,
                                bool output,
                                const IContainer* context) -> Text
{
    AssemblyProgram::Slot slot;
    slot.Name = NumberName("__vs_slot", _program.Slots.Count());
    slot.SourceName = display;
    slot.Type = _symbols
                    ? FunctionLookup(*_symbols, context ? context : _sourceRoot).ResolveType(declaration.DeclaredType)
                    : declaration.DeclaredType;
    slot.IsInput = input;
    slot.IsOutput = output;
    slot.IsReference = declaration.IsReference;
    slot.IsReadOnly = declaration.IsConst;
    slot.Declaration = &declaration;
    // Being declared local does not take a scalar's address. Actual address
    // operands are discovered after inlining, before register assignment.
    const bool scalar = slot.Type.IsCoreValue() || slot.Type.Type == TypeInfo::Kind::Boolean ||
                        slot.Type.Type == TypeInfo::Kind::Enum || slot.Type.Type == TypeInfo::Kind::Pointer;
    slot.IsAddressTaken = bool(declaration.Construct) ||
                          (declaration.Type == VariableDeclaration::Kind::Local && !scalar);
    const auto name = slot.Name;
    _program.Slots.Add(static_cast<AssemblyProgram::Slot&&>(slot));
    return name;
}

auto NodeLowerer::Builder::AddBinding(
    const Text& name, const Text& operand, const TypeInfo& type, bool writable, bool constant) -> bool
{
    for (const auto& binding : _bindings)
        if (binding.Name.Equals(name))
            return Fail("Duplicate bound symbol: ", name);
    Binding binding;
    binding.Name = name;
    binding.Operand = operand;
    binding.Type = type;
    binding.Writable = writable;
    binding.Constant = constant;
    if (!_hasBlueprintMembers && _symbols && type.Type == TypeInfo::Kind::Graph)
    {
        const auto resolved = FunctionLookup(*_symbols, _sourceRoot).ResolveType(type);
        if (resolved.SymbolId)
            _hasBlueprintMembers =
                reinterpret_cast<const IContainer*>(resolved.SymbolId)->BlueprintMembers.Count() != 0;
    }
    _bindings.Add(static_cast<Binding&&>(binding));
    return true;
}

auto NodeLowerer::Builder::Operand(const Text& expression,
                                   const VariableDeclaration& parameter,
                                   Text& value,
                                   const IContainer* parameterContext) -> bool
{
    const auto tokens = Tokenizer::Tokenize(expression);
    Text normalized;
    VEUtils::Array<Tokenizer::Token> meaningful;
    for (const auto& token : tokens)
        if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
        {
            normalized.Append(token.text.CStr(), token.text.Length());
            meaningful.Add(token);
        }
    for (const auto& binding : _bindings)
        if (binding.Name.Equals(normalized))
        {
            const auto actual =
                _symbols ? FunctionLookup(*_symbols, _sourceRoot).ResolveType(binding.Type) : binding.Type;
            const auto expected = _symbols
                                      ? FunctionLookup(*_symbols, parameterContext ? parameterContext : _sourceRoot)
                                            .ResolveType(parameter.DeclaredType)
                                      : parameter.DeclaredType;
            const bool category = expected.AcceptsCategory(actual);
            if ((!category && !actual.Name.Equals(expected.Name)) || !actual.ArrayShape.Equals(expected.ArrayShape))
                return Fail("Bound input type differs from parameter: ", parameter.Name);
            if (category && parameter.IsReference && !parameter.IsConst)
                return Fail("Specialize mutable category reference before lowering: ", parameter.Name);
            if (actual.SymbolId && expected.SymbolId && actual.SymbolId != expected.SymbolId)
                return Fail("Bound input type identity differs from parameter: ", parameter.Name);
            if (parameter.IsReference && !parameter.IsConst && !binding.Writable)
                return Fail("Mutable reference requires writable storage: ", normalized);
            value = binding.Operand;
            return true;
        }
    if (parameter.IsReference && !parameter.IsConst)
        return Fail("Mutable reference input is not a bound lvalue: ", expression);
    if (!Immediate(normalized))
        return Fail("Input expression is not bound to a value; bind calls/fields first: ", expression);
    value = normalized;
    return true;
}

auto NodeLowerer::Builder::SetupSlots() -> bool
{
    // Capture concrete pin-array extents before generating any instructions.
    // A shared Count identifier unifies all array parameters using that size.
    const auto constant = [&](const Text& name, size_t count) -> bool
    {
        for (const auto& existing : _constants)
            if (existing.Name.Equals(name))
                return existing.Value == count ? true : Fail("Conflicting compile-time array count: ", name);
        AssemblyPreprocessor::Constant value;
        value.Name = name;
        value.Value = count;
        _constants.Add(value);
        return true;
    };
    if (_specialization)
        for (const auto& supplied : _specialization->ArrayCounts)
        {
            const VariableDeclaration* pin = nullptr;
            for (size_t i = 0; i < _root.Fields.Count(); ++i)
                if (_root.GetField(i)->Name.Equals(supplied.Pin))
                    pin = _root.GetField(i);
            if (!pin || !pin->DeclaredType.IsArray())
                return Fail("Array-count specialization names a non-array parameter: ", supplied.Pin);
            Text key = supplied.Pin;
            key.Append(".Count");
            if (!constant(key, supplied.Count))
                return false;
        }
    for (size_t i = 0; i < _root.Fields.Count(); ++i)
    {
        const auto* pin = _root.GetField(i);
        const auto shape = pin->DeclaredType.ArrayShape;
        if (!shape.Length())
            continue;
        if (shape.Length() < 3 || shape[0] != '[' || shape[shape.Length() - 1] != ']')
            continue;
        const auto extent = shape.Substring(1, shape.Length() - 2);
        size_t count = 0;
        bool numeric = true;
        for (size_t n = 0; n < extent.Length(); ++n)
        {
            if (!VEUtils::IsDigit(extent[n]) || count > (SIZE_MAX - static_cast<size_t>(extent[n] - '0')) / 10)
            {
                numeric = false;
                break;
            }
            count = count * 10 + static_cast<size_t>(extent[n] - '0');
        }
        Text key = pin->Name;
        key.Append(".Count");
        if (numeric)
        {
            if (!constant(key, count))
                return false;
        }
        else
        {
            const AssemblyPreprocessor::Constant* supplied = nullptr;
            for (const auto& value : _constants)
                if (value.Name.Equals(key))
                    supplied = &value;
            if (supplied)
            {
                const size_t captured = supplied->Value;
                bool identifier = VEUtils::IsLetter(extent[0]) || extent[0] == '_';
                for (size_t n = 1; n < extent.Length(); ++n)
                    if (!VEUtils::IsLetterOrDigit(extent[n]) && extent[n] != '_')
                        identifier = false;
                if (!identifier)
                    return Fail("Bind a concrete one-dimensional array shape before specialization: ", shape);
                if (!constant(extent, captured))
                    return false;
            }
        }
    }
    // Resolve remaining arrays sharing a captured Count without inventing
    // a default size for unbound generic declarations.
    for (size_t i = 0; i < _root.Fields.Count(); ++i)
    {
        const auto* pin = _root.GetField(i);
        const auto shape = pin->DeclaredType.ArrayShape;
        if (shape.Length() < 3 || shape[0] != '[' || shape[shape.Length() - 1] != ']')
            continue;
        const auto extent = shape.Substring(1, shape.Length() - 2);
        for (size_t c = 0; c < _constants.Count(); ++c)
            if (_constants[c].Name.Equals(extent))
            {
                const size_t count = _constants[c].Value;
                Text key = pin->Name;
                key.Append(".Count");
                if (!constant(key, count))
                    return false;
                break;
            }
    }
    for (const auto& value : _constants)
    {
        AssemblyProgram::Constant captured;
        captured.Name = value.Name;
        captured.Value = value.Value;
        _program.Constants.Add(captured);
        if (!strchr(value.Name.CStr(), '.'))
        {
            if (_program.SpecializationKey.Length())
                _program.SpecializationKey.Append("_");
            _program.SpecializationKey.Append(value.Name.CStr());
            _program.SpecializationKey.Append("_");
            _program.SpecializationKey.Append(NumberName("", value.Value).CStr());
        }
    }
    _program.Declaration = &_root;
    _program.IsPure = _root.IsPure;
    _program.CompilerValueOperation = unsigned(_root.CompilerValueOperation);
    _program.CompilerValueType = _root.CompilerValueType;
    if (_program.CompilerValueOperation)
    {
        MemoryLayout::Info layout;
        if (MemoryLayout::Get(_program.CompilerValueType, _symbols, _owner, layout))
        {
            _program.CompilerValueType.NativeSize = layout.Size;
            _program.CompilerValueType.NativeAlignment = layout.Alignment;
            _program.CompilerValueManaged = layout.Managed;
        }
    }
    _program.HasImplicitEntry = _root.GetExecutionKind() != NodeDeclaration::ExecutionKind::Explicit;
    _program.Attributes = _root.Attributes;
    int headerRound = 0, headerSquare = 0;
    for (const auto& token : Tokenizer::Tokenize(_root.Generate()))
    {
        if (token.text.Equals(Text("{")) && !headerRound && !headerSquare)
            break;
        if (token.text.Equals(Text("(")))
            ++headerRound;
        else if (token.text.Equals(Text(")")))
            --headerRound;
        if (token.text.Equals(Text("[")))
            ++headerSquare;
        else if (token.text.Equals(Text("]")))
            --headerSquare;
        if (!headerRound && !headerSquare)
        {
            if (token.text.Equals(Text("async")))
                _program.IsAsync = true;
            if (token.text.Equals(Text("cpu")) || token.text.Equals(Text("gpu")))
                _program.Target = token.text;
        }
    }
    if (_owner)
    {
        _program.Owner = QualifiedContainer(_symbols, *_owner);
        if (_root.Accessor != NodeDeclaration::AccessorKind::None)
        {
            const auto full = DeclarationNames::Qualified(_symbols, _root);
            if (full.Length() > _program.Owner.Length())
                _program.Name = full.Substring(_program.Owner.Length() + 1);
        }
        if (_owner->GetKind() == IContainer::ContainerKind::Graph &&
            _root.CompilerValueOperation == IContainer::ValueOperation::None)
        {
            _program.CompilerValueType =
                FunctionLookup(*_symbols, _owner).ResolveType(TypeInfo::FromName(_program.Owner.CStr()));
            _program.ReceiverType = _program.Owner;
            _program.ReceiverType.Append("Data");
            _program.Receiver = Text("this");
        }
        // Value-type methods access storage through their explicit `this`
        // reference. Only graphs own an implicit receiver and libraries globals.
        for (size_t i = 0; _owner->GetKind() != IContainer::ContainerKind::Struct && i < _owner->Fields.Count(); ++i)
        {
            const auto* field = _owner->GetField(i);
            AssemblyProgram::Field bound;
            bound.Owner = _program.Owner;
            bound.IsGlobal = _owner->GetKind() == IContainer::ContainerKind::Library;
            bound.Name = bound.IsGlobal ? AssemblyProgram::GlobalName(bound.Owner, field->Name) : field->Name;
            bound.Type =
                _symbols ? FunctionLookup(*_symbols, _owner).ResolveType(field->DeclaredType) : field->DeclaredType;
            bound.IsReadOnly = field->IsConst;
            bound.Declaration = field;
            _program.Fields.Add(bound);
        }
    }
    const auto add = [&](const VariableDeclaration& field) -> bool
    {
        if (field.Type == VariableDeclaration::Kind::Parameter)
        {
            AssemblyProgram::Parameter parameter;
            parameter.Name = field.Name;
            parameter.Type =
                _symbols ? FunctionLookup(*_symbols, _sourceRoot).ResolveType(field.DeclaredType) : field.DeclaredType;
            Text key = field.Name;
            key.Append(".Count");
            for (const auto& value : _constants)
                if (value.Name.Equals(key))
                {
                    parameter.Type.ArrayShape = Text("[");
                    parameter.Type.ArrayShape.Append(NumberName("", value.Value).CStr());
                    parameter.Type.ArrayShape.Append("]");
                }
            parameter.IsOutput = field.Flow == VariableDeclaration::Direction::Out;
            parameter.IsReference = field.IsReference;
            parameter.IsReadOnly = field.IsConst;
            parameter.Attributes = field.Attributes;
            parameter.Declaration = &field;
            parameter.HasDefault = field.HasDefault;
            if (field.Default)
                parameter.Default = Tokens(field.Default->Tokens);
            _program.Parameters.Add(static_cast<AssemblyProgram::Parameter&&>(parameter));
        }
        if (field.DeclaredType.Name.Equals(Text("exec")))
            return true;
        const bool parameter = field.Type == VariableDeclaration::Kind::Parameter;
        if (_root.HasUnboundBody && field.Type == VariableDeclaration::Kind::Local && field.Construct)
            return true;
        if (field.DeclaredType.IsWildcard() && field.Type != VariableDeclaration::Kind::Local &&
            !field.DeclaredType.Format &&
            !(parameter && (field.IsReference || field.Flow == VariableDeclaration::Direction::Out) &&
              !field.DeclaredType.IsArray()))
            return Fail("Wildcard execution requires a reference/output parameter or concrete specialization: ",
                        field.Name);
        if (!parameter && field.IsReference)
            return Fail("Bind local reference aliases before lowering: ", field.Name);
        const auto operand = Slot(field,
                                  field.Name,
                                  parameter && field.Flow == VariableDeclaration::Direction::In,
                                  parameter && field.Flow == VariableDeclaration::Direction::Out);
        Text key = field.Name;
        key.Append(".Count");
        for (const auto& value : _constants)
            if (value.Name.Equals(key))
            {
                auto& shape = _program.Slots[_program.Slots.Count() - 1].Type.ArrayShape;
                shape = Text("[");
                shape.Append(NumberName("", value.Value).CStr());
                shape.Append("]");
            }
        return AddBinding(field.Name, operand, _program.Slots[_program.Slots.Count() - 1].Type, !field.IsConst);
    };
    for (size_t i = 0; i < _root.Fields.Count(); ++i)
        if (const auto* field = _root.GetField(i))
            if (!add(*field))
                return false;
    for (const auto& local : _root.Locals)
        if (!add(local))
            return false;
    for (const auto& field : _program.Fields)
    {
        const Text sourceName = field.Declaration ? field.Declaration->Name : field.Name;
        bool shadowed = false;
        for (const auto& binding : _bindings)
            if (binding.Name.Equals(sourceName))
                shadowed = true;
        Text operand = field.IsGlobal ? field.Name : Text("this.");
        if (!field.IsGlobal)
            operand.Append(field.Name.CStr());
        if (!shadowed && !AddBinding(sourceName, operand, field.Type, !field.IsReadOnly))
            return false;
        if (!AddBinding(operand, operand, field.Type, !field.IsReadOnly))
            return false;
        if (field.IsGlobal)
        {
            Text qualified = field.Owner;
            qualified.Append(".");
            qualified.Append(sourceName.CStr());
            if (!AddBinding(qualified, operand, field.Type, !field.IsReadOnly))
                return false;
        }
    }
    return true;
}

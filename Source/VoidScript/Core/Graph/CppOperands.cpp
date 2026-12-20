#include "Internal/CppBackend.h"

auto CppGenerator::Backend::Reg(size_t reg, K type) -> Text
{
    type = Normalize(type == K::Boolean ? K::SignedInt : type);
    if (!ScalarName(type))
    {
        Fail("Register type is uninitialized, ambiguous at a branch merge, or unsupported.");
        return {};
    }
    Used[reg][static_cast<size_t>(type)] = true;
    Text n("r");
    n.Append(Number(reg).CStr());
    n.Append("_");
    n.Append(type == K::Pointer ? "address" : ScalarName(type));
    return n;
}

auto CppGenerator::Backend::Literal(const P& p) -> Text
{
    Text text = p.ParamiterText;
    uint64_t enumBits;
    if (AssemblyValidator::TryEnumValue(p, enumBits))
    {
        char raw[48];
        snprintf(raw, sizeof(raw), "UINT64_C(%llu)", static_cast<unsigned long long>(enumBits));
        return Cast(Type(p.DefincionType).CStr(), Text(raw));
    }
    if (text.Equals(Text("null")))
        return Text("nullptr");
    if (text.Equals(Text("true")))
        return Text("1");
    if (text.Equals(Text("false")))
        return Text("0");
    if (text.Length() && (text[0] == '\'' || text[0] == '"'))
        return text;
    // Lexically remove only the language's explicit numeric type suffix.
    const char* suffixes[] = {"sb", "us", "ul", "b", "s", "i", "u", "l", "f", "d", "h"};
    for (auto suffix : suffixes)
    {
        const size_t n = strlen(suffix);
        if (text.Length() > n && text.Substring(text.Length() - n, n).Equals(Text(suffix)))
        {
            if ((suffix[0] == 'f' || suffix[0] == 'd' || suffix[0] == 'b') && text.Length() > 2 && text[0] == '0' &&
                (text[1] == 'x' || text[1] == 'X'))
                continue;
            text = text.Substring(0, text.Length() - n);
            break;
        }
    }
    const auto t = StorageType(p);
    if (t.Type == K::Pointer)
    {
        Fail("pointer literals must use null; integers require an explicit ReinterpretCast.");
        return {};
    }
    if (t.Type == K::Enum)
        return Cast(Type(t).CStr(), text);
    if (const char* cpp = ScalarName(t.Type))
        return Cast(cpp, text);
    Fail("Unsupported constant literal type: ");
    Error.Append(t.Name);
    Error.Append(" value ");
    Error.Append(p.ParamiterText);
    return {};
}

auto CppGenerator::Backend::CallbackOperand(const AssemblyProgram::Callback& callback) -> Text
{
    size_t target = None;
    for (size_t n = 0; n < Programs.Count(); ++n)
        if (Programs[n].Declaration == callback.Declaration)
        {
            target = n;
            break;
        }
    if (target == None)
    {
        Fail("Callback target was not retained.");
        return {};
    }
    NeedsCallbacks = true;
    const auto& function = Programs[target];
    Text result("vs_callbacks.Add(");
    if (callback.Receiver.Length())
    {
        if (!callback.Receiver.Equals(Text("this")) || !Current->ReceiverType.Length())
        {
            Fail("Compiled callbacks require their declared graph receiver.");
            return {};
        }
        NeedsGraphReferences = true;
        const Text receiver = ReceiverObject();
        result.Append(receiver);
        result.Append(".__Object,[raw=");
        result.Append(receiver);
        result.Append(".__Object](void* const* arguments,size_t count)->bool{if(count!=");
        result.Append(Number(function.Parameters.Count()));
        result.Append(")return false;vs_callback_view<");
        result.Append(RecordName(function.Owner));
        result.Append("> view(raw);view.Value.");
        result.Append(MemberNames[target]);
    }
    else
    {
        result.Append("[](void* const* arguments,size_t count)->bool{if(count!=");
        result.Append(Number(function.Parameters.Count()));
        result.Append(")return false;");
        result.Append(Names[target]);
    }
    result.Append("(");
    for (size_t n = 0; n < function.Parameters.Count(); ++n)
    {
        if (n)
            result.Append(",");
        result.Append("*static_cast<");
        result.Append(Type(function.Parameters[n].Type));
        result.Append("*>(arguments[");
        result.Append(Number(n));
        result.Append("])");
    }
    result.Append(");return true;})");
    return result;
}

auto CppGenerator::Backend::Operand(const P& p, const State& state, bool output, K written) -> Text
{
    for (const auto& callback : Current->Callbacks)
        if (callback.Symbol.Equals(p.ParamiterText))
            return CallbackOperand(callback);
    if (p.IsIndirect)
    {
        NeedsMemory = true;
        const auto type = Type(p.DefincionType);
        if (Single(state.Types[p.Range.End.Register]) != K::Pointer)
        {
            Fail("Typed storage requires a pointer register.");
            return {};
        }
        Text value("*static_cast<");
        value.Append(type);
        value.Append("*>(vs_memory_span(");
        value.Append(Reg(p.Range.End.Register, K::Pointer));
        value.Append(",0,sizeof(");
        value.Append(type);
        value.Append(")))");
        return value;
    }

    if (p.IsAddress)
    {
        P base = p;
        base.ParamiterText = p.AddressSource;
        base.IsAddress = false;
        base.Operand = I::OperandKind::Variable;
        base.DefincionType = p.AddressType;
        Text value("const_cast<void*>(static_cast<const void*>(&(");
        value.Append(Operand(base, state).CStr());
        value.Append(")))");
        return value;
    }
    size_t reg;
    if (AssemblyRegister::TryParse(p.ParamiterText, reg))
        return Reg(reg, output ? written : Single(ValueType(p, state)));
    if (p.ParamiterText.Equals(Text("_")))
    {
        Fail("Discarded calls need an explicitly typed output; unsupported in this backend yet.");
        return {};
    }
    if (p.Operand == I::OperandKind::Value || I::ClassifySyntax(p.ParamiterText) == I::SyntaxKind::Literal)
        return Literal(p);
    if (Current->ReceiverType.Length() && p.ParamiterText.Equals(Text("this")))
        return ReceiverObject();
    for (const auto& param : Current->Parameters)
        if (p.ParamiterText.Equals(param.Name))
            return ParameterName(param);
    const auto graphQuery = [&](const Text& root, const TypeInfo& type, const Text& value, Text& query) -> bool
    {
        if (type.Type != K::Graph || type.IsArray() || type.Format)
            return false;
        Text prefix = root;
        prefix.Append(".");
        if (p.ParamiterText.Length() <= prefix.Length() ||
            !p.ParamiterText.Substring(0, prefix.Length()).Equals(prefix))
            return false;
        const auto member = p.ParamiterText.Substring(prefix.Length());
        if (!member.Equals(Text("RefCount")) && !member.Equals(Text("IsValid")))
            return false;
        query = Text(member.Equals(Text("RefCount")) ? "VoidScriptRuntime::GraphObjectStorage::Count("
                                                     : "VoidScriptRuntime::GraphObjectStorage::Valid(");
        query.Append(value);
        query.Append(".__Object)");
        return true;
    };
    Text query;
    if (Current->ReceiverType.Length())
    {
        TypeInfo receiver = TypeInfo::FromName(Current->Owner.CStr());
        receiver.Type = K::Graph;
        if (graphQuery(Text("this"), receiver, ReceiverObject(), query))
            return query;
    }
    for (const auto& param : Current->Parameters)
        if (graphQuery(param.Name, Resolve(param.Type), ParameterName(param), query))
            return query;
    for (const auto& field : Current->Fields)
    {
        Text root = field.IsGlobal ? field.Name : Text("this.");
        if (!field.IsGlobal)
            root.Append(field.Name);
        Text expression = field.IsGlobal ? Name(field.Name) : ReceiverFields();
        if (!field.IsGlobal)
            expression.Append(Name(field.Name));
        if (graphQuery(root, Resolve(field.Type), expression, query))
            return query;
    }
    const auto slotExpression = [&](const AssemblyProgram::Slot& slot) -> Text
    {
        if (slot.IsInput || slot.IsOutput)
            for (const auto& parameter : Current->Parameters)
                if (parameter.Name.Equals(slot.SourceName))
                    return ParameterName(parameter);
        Text value = Name(slot.Name);
        if (slot.Type.NativeSymbol && slot.Type.Type != K::Enum)
            value.Append(".Get()");
        return value;
    };
    const auto compositeMember =
        [&](const Text& root, const TypeInfo& rootType, const Text& expression, Text& result) -> bool
    {
        TypeInfo rootBacking;
        Text rootField;
        if ((!rootType.Format && rootType.Type != K::Struct && rootType.Type != K::Graph && !rootType.IsArray() &&
             !MemoryLayout::GraphArray(rootType, &Symbols, Current->Declaration, rootBacking, rootField)) ||
            p.ParamiterText.Length() <= root.Length() ||
            (p.ParamiterText[root.Length()] != '.' && p.ParamiterText[root.Length()] != '[') ||
            !p.ParamiterText.Substring(0, root.Length()).Equals(root))
            return false;
        TypeInfo type = rootType;
        result = expression;
        size_t at = root.Length();
        while (at < p.ParamiterText.Length())
        {
            if (p.ParamiterText[at] == '[')
            {
                size_t end = at + 1;
                while (end < p.ParamiterText.Length() && p.ParamiterText[end] != ']')
                    ++end;
                TypeInfo backing;
                Text field;
                Text countField;
                if (MemoryLayout::GraphArray(type, &Symbols, Current->Declaration, backing, field, &countField))
                {
                    if (end == p.ParamiterText.Length())
                        return false;
                    const auto& tree = *backing.Format;
                    auto element = tree.SubType(tree.Nodes[tree.Root].Element);
                    P index;
                    index.ParamiterText = p.ParamiterText.Substring(at + 1, end - at - 1);
                    index.DefincionType = TypeInfo::FromName("ulong");
                    const auto receiver = GraphData(result);
                    Text access("static_cast<");
                    access.Append(Type(element));
                    access.Append("*>(");
                    access.Append(receiver);
                    access.Append("->");
                    access.Append(Name(field));
                    access.Append(")[vs_checked_index(");
                    access.Append(Operand(index, state));
                    access.Append(",");
                    access.Append(receiver);
                    access.Append("->");
                    access.Append(Name(countField));
                    access.Append(")]");
                    result = access;
                    type = element;
                    at = end + 1;
                    continue;
                }
                if (end == p.ParamiterText.Length() || !type.IsArray())
                    return false;
                P index;
                index.ParamiterText = p.ParamiterText.Substring(at + 1, end - at - 1);
                index.DefincionType = TypeInfo::FromName("ulong");
                if (type.Format)
                {
                    const auto& tree = *type.Format;
                    const auto& shape = tree.Nodes[tree.Root];
                    if (shape.Form != TypeFormat::Kind::Array)
                        return false;
                    result.Append("[");
                    result.Append(Operand(index, state));
                    result.Append("]");
                    type = tree.SubType(shape.Element);
                }
                else
                {
                    MemoryRange range;
                    Text raw = type.Name;
                    raw.Append(type.ArrayShape);
                    if (!MemoryRange::Parse(raw, range) || range.End.IsRegister)
                        return false;
                    result.Append("[vs_checked_index(");
                    result.Append(Operand(index, state));
                    result.Append(",");
                    result.Append(Number(size_t(range.End.Value)));
                    result.Append(")]");
                    type.ArrayShape.Clear();
                }
                at = end + 1;
                continue;
            }
            if (p.ParamiterText[at] != '.')
                return false;
            ++at;
            size_t end = at;
            while (end < p.ParamiterText.Length() && p.ParamiterText[end] != '.' && p.ParamiterText[end] != '[')
                ++end;
            const auto member = p.ParamiterText.Substring(at, end - at);
            TypeInfo next;
            size_t offset = 0;
            TypeInfo backing;
            Text backingField;
            if ((member.Equals(Text("Count")) || member.Equals(Text("Data"))) &&
                MemoryLayout::GraphArray(type, &Symbols, Current->Declaration, backing, backingField))
            {
                const auto* record = Container(type.Name);
                result = GraphData(result);
                result.Append("->");
                result.Append(Name(member.Equals(Text("Data")) ? backingField : record->Declaration->ArrayCountField));
                type = TypeInfo::FromName(member.Equals(Text("Data")) ? "pointer" : "ulong");
                at = end;
                continue;
            }
            if (type.IsWildcard() && member.Equals(Text("IsValid")))
            {
                result.Append(".IsValid()");
                type = TypeInfo::FromName("bool");
                at = end;
                continue;
            }
            if (type.Type == K::Graph && !type.IsArray() && !type.Format)
            {
                const auto* record = Container(type.Name);
                bool found = false;
                if (record)
                    for (const auto& field : record->Fields)
                        if (field.Name.Equals(member))
                        {
                            next = Resolve(field.Type);
                            found = true;
                            break;
                        }
                if (!found)
                    return false;
                result = GraphData(result);
                result.Append("->");
                result.Append(Name(member));
                type = next;
                at = end;
                continue;
            }
            if (!MemoryLayout::Member(type, member, &Symbols, Current->Declaration, next, offset))
                return false;
            result.Append(".");
            result.Append(type.Format && type.Format->Nodes[type.Format->Root].Form == TypeFormat::Kind::Array
                              ? member
                              : Name(member));
            type = next;
            at = end;
        }
        return true;
    };
    Text member;
    if (Current->ReceiverType.Length())
    {
        const auto type =
            FunctionLookup(Symbols, Current->Declaration).ResolveType(TypeInfo::FromName(Current->Owner.CStr()));
        if (compositeMember(Text("this"), type, ReceiverObject(), member))
            return member;
    }
    for (const auto& param : Current->Parameters)
        if (compositeMember(param.Name, param.Type, ParameterName(param), member))
            return member;
    for (const auto& field : Current->Fields)
    {
        Text root = field.IsGlobal ? field.Name : Text("this.");
        if (!field.IsGlobal)
            root.Append(field.Name);
        Text expression = field.IsGlobal ? Name(field.Name) : ReceiverFields();
        if (!field.IsGlobal)
            expression.Append(Name(field.Name));
        if (compositeMember(root, field.Type, expression, member))
            return member;
    }
    for (const auto& container : Module.Containers)
        if (container.Kind == IContainer::ContainerKind::Library)
            for (const auto& field : container.Fields)
            {
                Text root = container.Name;
                root.Append(".");
                root.Append(field.Declaration ? field.Declaration->Name : field.Name);
                if (p.ParamiterText.Equals(root))
                    return Name(field.Name);
                if (compositeMember(root, Resolve(field.Type), Name(field.Name), member))
                    return member;
            }
    for (const auto& slot : Current->Slots)
        if (compositeMember(slot.Name, slot.Type, slotExpression(slot), member))
            return member;
    // Member access retains the declared receiver, including parameters whose
    // bound storage symbol is a lowered slot rather than the source name.
    for (const auto& param : Current->Parameters)
    {
        Text bases[2] = {param.Name, Text()};
        for (const auto& slot : Current->Slots)
            if ((slot.IsInput || slot.IsOutput) && slot.SourceName.Equals(param.Name))
                bases[1] = slot.Name;
        for (const auto& base : bases)
            if (base.Length() && p.ParamiterText.Length() > base.Length() && p.ParamiterText[base.Length()] == '.' &&
                p.ParamiterText.Substring(0, base.Length()).Equals(base))
            {
                const auto type = Resolve(param.Type);
                if (type.NativeSymbol)
                    continue;
                Text value = ParameterName(param);
                if (type.Type == K::Graph)
                    value = GraphData(value);
                value.Append(type.Type == K::Graph ? "->" : ".");
                value.Append(
                    Name(p.ParamiterText.Substring(base.Length() + 1, p.ParamiterText.Length() - base.Length() - 1))
                        .CStr());
                return value;
            }
    }
    // BindOperands emits one entry per parameter in instruction order.
    // Look only at this instruction, rather than rescanning the entire body.
    for (size_t n = OperandOffsets[PC]; n < OperandOffsets[PC + 1]; ++n)
    {
        const auto& ref = Current->Operands[n];
        if (ref.Argument >= Current->Code[PC].Paramiters.Count() || &Current->Code[PC].Paramiters[ref.Argument] != &p)
            continue;
        if (ref.Kind == AssemblyProgram::StorageKind::Parameter && ref.Index < Current->Parameters.Count())
            return ParameterName(Current->Parameters[ref.Index]);
        if ((ref.Kind == AssemblyProgram::StorageKind::InstanceField ||
             ref.Kind == AssemblyProgram::StorageKind::LibraryField) &&
            ref.Index < Current->Fields.Count())
        {
            const auto& f = Current->Fields[ref.Index];
            if (f.IsGlobal)
                return Name(f.Name);
            Text s = ReceiverFields();
            s.Append(Name(f.Name).CStr());
            return s;
        }
    }
    if (p.ParamiterText.Length() > 5 && p.ParamiterText.Substring(0, 5).Equals(Text("this.")))
    {
        Text s = ReceiverFields();
        s.Append(Name(p.ParamiterText.Substring(5, p.ParamiterText.Length() - 5)).CStr());
        return s;
    }
    for (const auto& slot : Current->Slots)
        if (slot.Name.Equals(p.ParamiterText))
            return slotExpression(slot);
    for (const auto& field : Current->Fields)
        if (!field.IsGlobal)
        {
            Text name("this.");
            name.Append(field.Name.CStr());
            if (p.ParamiterText.Equals(name))
            {
                Text value = ReceiverFields();
                value.Append(Name(field.Name).CStr());
                return value;
            }
        }
    for (const auto& d : Module.Containers)
        for (const auto& f : d.Fields)
            if (f.IsGlobal && p.ParamiterText.Equals(f.Name))
                return Name(f.Name);
    Fail("Operand cannot be mapped to concrete C++ storage: ");
    Error.Append(p.ParamiterText);
    return {};
}

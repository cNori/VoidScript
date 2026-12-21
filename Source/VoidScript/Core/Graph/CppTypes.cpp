#include "Internal/CppBackend.h"

auto CppGenerator::Backend::Container(const Text& name) const -> const NodeLowerer::Data*
{
    for (const auto& d : Module.Containers)
        if (d.Name.Equals(name))
            return &d;
    return nullptr;
}

auto CppGenerator::Backend::Resolve(const TypeInfo& t) const -> TypeInfo
{
    return FunctionLookup(Symbols, Current ? Current->Declaration : nullptr).ResolveType(t);
}

auto CppGenerator::Backend::RegisterKind(const TypeInfo& t) const -> K
{
    if (t.Type == K::Bit)
        return t.PackedBitCount() > 64 ? K::Struct : t.PackedBitCarrier();
    if (t.Type == K::Enum)
    {
        MemoryLayout::Info layout;
        if (MemoryLayout::Get(t, &Symbols, Current ? Current->Declaration : nullptr, layout))
            return layout.Primitive.Type;
    }
    return t.Type;
}

auto CppGenerator::Backend::Type(const TypeInfo& source) -> Text
{
    const auto t = Resolve(source);
    if (t.Format)
    {
        Text error;
        if (!t.Format->ValidateNaming(error))
            return Fail(error.CStr()), Text();
        NeedsFormats = true;
        const auto& tree = *t.Format;
        const auto& node = tree.Nodes[tree.Root];
        if (node.Form == TypeFormat::Kind::Array)
        {
            size_t count = 0;
            if (!tree.FixedCount(tree.Root, count))
                return Fail("Resolve array extents before native generation."), Text();
            Text result("VoidScriptRuntime::FormatArray<");
            result.Append(Type(tree.SubType(node.Element)));
            result.Append(",");
            result.Append(Number(count));
            result.Append(">");
            return result;
        }
        const Text name = Name(node.Type.Name);
        if (NamingTypes)
            return name;
        for (const auto& known : DefinedFormats)
            if (known.Equals(node.Key))
                return name;
        // Resolve child definitions first, so generated group definitions are
        // dependency ordered and never depend on their source placement.
        Text definition("struct ");
        definition.Append(name);
        definition.Append("\n{\n");
        for (const auto& member : node.Members)
        {
            definition.Append("    ");
            definition.Append(QualifiedType(tree.SubType(member.Type), tree.Nodes[member.Type].ReadOnly));
            definition.Append(" ");
            if (member.HasName)
                definition.Append(Name(member.Name));
            else
            {
                definition.Append("vs_member_");
                definition.Append(Number(member.Ordinal));
            }
            definition.Append(";\n");
        }
        definition.Append("    bool operator==(const ");
        definition.Append(name);
        definition.Append("& other) const {return true");
        for (const auto& member : node.Members)
        {
            definition.Append(" && VoidScriptRuntime::ValueEquals(");
            definition.Append(Name(member.Name));
            definition.Append(",other.");
            definition.Append(Name(member.Name));
            definition.Append(",0)");
        }
        definition.Append(";}\n};\n\n");
        FormatDefinitions.Append(definition);
        DefinedFormats.Add(node.Key);
        return name;
    }
    if (t.Type == K::Bit)
    {
        const size_t count = t.PackedBitCount();
        if (!count)
            return Fail("Unresolved packed bit width."), Text();
        Text result(count <= 64 ? "vs_bit_value<" : "vs_packed_bits<");
        if (count <= 64)
        {
            result.Append(ScalarName(t.PackedBitCarrier()));
            result.Append(",");
        }
        result.Append(Number(count));
        result.Append(">");
        return result;
    }
    if (t.IsWildcard())
    {
        NeedsWildcard = true;
        return Text("VoidScriptRuntime::WildcardValue");
    }
    if (t.Type == K::Event)
        return Text("void*"); // Revocable callback handle, matching the runtime layout.
    if (t.IsArray())
    {
        MemoryRange range;
        Text raw = t.Name;
        raw.Append(t.ArrayShape.CStr());
        if (!MemoryRange::Parse(raw, range) || range.ExplicitStart || range.End.IsRegister)
        {
            Fail("Unresolved array storage type: ");
            Error.Append(raw);
            return Text();
        }
        TypeInfo element = t;
        element.ArrayShape.Clear();
        Text result("vs_array<");
        result.Append(Type(element).CStr());
        result.Append(",");
        result.Append(Number(static_cast<size_t>(range.End.Value)).CStr());
        result.Append(">");
        return result;
    }
    if (const auto* name = ScalarName(t.Type))
        return Text(name);
    if (t.Type == K::Enum && !t.NativeSymbol)
    {
        MemoryLayout::Info layout;
        if (MemoryLayout::Get(t, &Symbols, nullptr, layout) && layout.Primitive.IsBuiltin())
            return Type(layout.Primitive);
    }
    if (const auto* d = Container(t.Name))
    {
        const auto native = NativeName(d->Declaration);
        if (native.Length())
        {
            for (const auto& section : d->Declaration->Attributes)
                for (const auto& attr : section.Attributes)
                    if (attr.Name.Equals(Text("NativeCppHeader")))
                        for (const auto& token : attr.Arguments)
                            if (token.text.Length() > 1 && token.text[0] == '"')
                            {
                                Text header("#include ");
                                header.Append(token.text);
                                header.Append("\n");
                                bool known = false;
                                for (const auto& h : Headers)
                                    if (h.Equals(header))
                                        known = true;
                                if (!known)
                                    Headers.Add(header);
                            }
            return native;
        }
        if (d->Kind == IContainer::ContainerKind::Graph)
        {
            NeedsGraphReferences = true;
            return RecordName(d->Name);
        }
        if (d->Kind == IContainer::ContainerKind::Struct)
        {
            if (!NamingTypes && !RecordDefinition(*d))
                return {};
            return RecordName(d->Name);
        }
    }
    Text detail("Unsupported C++ value type: ");
    detail.Append(t.Name);
    detail.Append(" (kind ");
    detail.Append(Number(static_cast<size_t>(t.Type)));
    detail.Append(")");
    Fail(detail.CStr());
    return {};
}

auto CppGenerator::Backend::QualifiedType(const TypeInfo& type, bool readOnly) -> Text
{
    Text result = Type(type);
    if (!readOnly)
        return result;
    if (Resolve(type).Type == K::Pointer)
    {
        result.Append(" const");
        return result;
    }
    Text qualified("const ");
    qualified.Append(result.CStr());
    return qualified;
}

auto CppGenerator::Backend::GraphData(const Text& value) -> Text
{
    Text result("vs_graph_get(");
    result.Append(value);
    result.Append(")");
    return result;
}

auto CppGenerator::Backend::LiteralBaseStorage(const NodeLowerer::Data& owner,
                                               const AssemblyProgram::Field& field) const -> bool
{
    if (owner.Declaration && owner.Declaration->CompilerLiteralExtension.IsArray() && field.Name.Equals(Text("base")))
        return true;
    if (owner.Declaration)
        for (const auto& child : owner.Declaration->Declarations)
            if (const auto* node = dynamic_cast<const IContainer*>(child.Get()))
                if (!node->LiteralBaseField.IsEmpty() &&
                    node->LiteralBaseField.Equals(field.Declaration ? field.Declaration->Name : field.Name))
                    return true;
    return false;
}

auto CppGenerator::Backend::LiteralBaseInitialization(const AssemblyProgram& function) -> Text
{
    if (!function.Declaration || function.Declaration->LiteralBaseField.IsEmpty() || !function.Parameters.Count() ||
        !function.Parameters[0].Type.IsArray())
        return {};
    const auto& input = function.Parameters[0];
    Text data = ParameterName(input), count;
    if (input.Type.Format)
    {
        count = data;
        count.Append(".Count");
        data.Append(".Data");
    }
    else
    {
        MemoryRange range;
        Text shape = input.Type.Name;
        shape.Append(input.Type.ArrayShape);
        if (!MemoryRange::Parse(shape, range))
        {
            Fail("Invalid blueprint literal buffer shape.");
            return {};
        }
        count = Number(size_t(range.End.Value));
    }
    Text destination;
    if (function.ReceiverType.Length())
    {
        destination = GraphData(EmitInstanceBody ? Text("(*this)") : Text("self"));
        destination.Append("->");
        destination.Append(Name(function.Declaration->LiteralBaseField));
    }
    else
        destination = Name(AssemblyProgram::GlobalName(function.Owner, function.Declaration->LiteralBaseField));
    Text code("    if(!");
    code.Append(destination);
    code.Append(".Initialize(");
    code.Append(count);
    code.Append(",");
    code.Append(data);
    code.Append(",");
    code.Append(count);
    code.Append("))abort();\n");
    return code;
}

auto CppGenerator::Backend::GraphDestroy(const Text& owner) -> Text
{
    for (size_t n = 0; n < Programs.Count(); ++n)
        if (Keep[n] && Programs[n].Owner.Equals(owner) && Programs[n].Name.Equals(Text("Destroy")) &&
            !Programs[n].Parameters.Count())
        {
            Text callback = RecordName(owner);
            callback.Append("::__ve_release");
            return callback;
        }
    return Text("nullptr");
}

auto CppGenerator::Backend::GraphPrepare(const Text& value, const Text& owner) -> Text
{
    Text data = RecordName(owner);
    Text result("vs_graph_storage.Prepare(");
    result.Append(value);
    result.Append(".__Object");
    result.Append(",vs_graph_type<");
    result.Append(data);
    result.Append(">(),");
    result.Append(GraphDestroy(owner));
    result.Append(")");
    return result;
}

auto CppGenerator::Backend::GraphConstructor(const AssemblyProgram& function) const -> bool
{
    if (!function.ReceiverType.Length())
        return false;
    if (NativeConstructor(function) || function.Name.Equals(Text("Make")) ||
        (function.Declaration && function.Declaration->CompilerArrayConstructor))
        return true;
    for (const auto& record : Module.Containers)
        for (const auto& field : record.Fields)
            if (field.Declaration && field.Declaration->Construct && field.Type.Name.Equals(function.Owner) &&
                field.Declaration->Construct->ConstructorName.Equals(function.Name))
                return true;
    for (const auto& body : Programs)
        for (const auto& slot : body.Slots)
            if (slot.Declaration && slot.Declaration->Construct && slot.Type.Name.Equals(function.Owner) &&
                slot.Declaration->Construct->ConstructorName.Equals(function.Name))
                return true;
    return false;
}

auto CppGenerator::Backend::GraphLifecycle(const AssemblyProgram& function) const -> bool
{
    return GraphConstructor(function) ||
           (function.ReceiverType.Length() && function.Name.Equals(Text("Destroy")) && !function.Parameters.Count());
}

auto CppGenerator::Backend::Marked(const AssemblyProgram& function, const char* name) const -> bool
{
    if (function.Declaration)
        for (const auto& section : function.Declaration->Attributes)
            for (const auto& attr : section.Attributes)
                if (attr.Name.Equals(Text(name)))
                    return true;
    return false;
}

auto CppGenerator::Backend::NativeConstructors(const Text& owner) const -> bool
{
    for (const auto& function : Programs)
        if (function.Owner.Equals(owner) && NativeConstructor(function))
            return true;
    return false;
}

auto CppGenerator::Backend::DirectNativeBase(const NodeLowerer::Data& d) const -> Text
{
    for (const auto& base : d.Bases)
    {
        const auto type = FunctionLookup(Symbols, d.Declaration).ResolveType(base);
        const auto* parent = Container(type.Name);
        if (parent)
        {
            const auto name = NativeName(parent->Declaration);
            if (name.Length())
                return name;
        }
    }
    return {};
}

auto CppGenerator::Backend::NativeConstructor(const AssemblyProgram& function) const -> bool
{
    if (Marked(function, "NativeCppCopyConstructor"))
        return true;
    if (function.Declaration)
        for (const auto& section : function.Declaration->Attributes)
            for (const auto& attr : section.Attributes)
                if (attr.Name.Equals(Text("NativeCppConstructor")))
                    return true;
    return false;
}

auto CppGenerator::Backend::NativeBase(const Text& owner, const char* native, size_t depth) const -> bool
{
    if (depth > 64)
        return false;
    const auto* record = Container(owner);
    if (!record)
        return false;
    if (NativeName(record->Declaration).Equals(Text(native)))
        return true;
    if (record->Declaration)
        for (const auto& base : record->Declaration->NativeBases)
            if (base.Equals(Text(native)))
                return true;
    for (const auto& base : record->Bases)
    {
        const auto type = FunctionLookup(Symbols, record->Declaration).ResolveType(base);
        if (NativeBase(type.Name, native, depth + 1))
            return true;
    }
    return false;
}

auto CppGenerator::Backend::ReceiverFields() const -> Text
{
    if (PC < ReceiverAccess.Count() && ReceiverAccess[PC])
        return Text("__ve_receiver_data->");
    return Text(EmitInstanceBody ? "vs_graph_get(*this)->" : "vs_graph_get(self)->");
}

auto CppGenerator::Backend::ReceiverObject() const -> Text
{
    return Text(EmitInstanceBody ? "(*this)" : "self");
}

auto CppGenerator::Backend::ParameterName(const AssemblyProgram::Parameter& p) const -> Text
{
    Text n(p.IsOutput ? "out_" : "in_");
    n.Append(Name(p.Name).CStr());
    return n;
}

auto CppGenerator::Backend::Signature(size_t index, bool memberDeclaration, bool sourceBody) -> Text
{
    const auto& f = Programs[index];
    Text out;
    if (f.ReceiverType.Length())
    {
        if (memberDeclaration)
        {
            const auto* owner = Container(f.Owner);
            if (f.IsExported && (!owner || !owner->IsExported))
                out.Append("VS_EXPORT ");
        }
        else if (Options.FullyOptimize && (!LibraryMode() || HasExports()))
            out.Append("inline ");
        out.Append("void ");
        if (sourceBody)
        {
            out.Append("__ve_");
            out.Append(MemberNames[index]);
            out.Append("_body");
        }
        else
            out.Append(memberDeclaration ? MemberNames[index] : Names[index]);
    }
    else
    {
        out.Append(f.IsExported                                                ? "VS_EXPORT void "
                   : Options.FullyOptimize && (!LibraryMode() || HasExports()) ? "inline void "
                                                                               : "void ");
        out.Append(Names[index]);
    }
    out.Append("(");
    bool comma = false;
    for (const auto& p : f.Parameters)
    {
        if (!p.IsOutput && !p.IsReference && Resolve(p.Type).Type == K::Graph && !p.Type.IsArray())
        {
            bool copy = false;
            const auto owner = Resolve(p.Type).Name;
            for (size_t n = 0; n < Programs.Count(); ++n)
                if (Keep[n] && Programs[n].Owner.Equals(owner) && Programs[n].Name.Equals(Text("Copy")) &&
                    Programs[n].Parameters.Count() == 1 && Programs[n].Parameters[0].IsReference &&
                    Programs[n].Parameters[0].IsReadOnly)
                    copy = true;
            if (!copy)
            {
                Fail("Graph value input requires user-defined Copy(in const Graph& source).");
                return {};
            }
        }
        if (p.IsOutput && p.IsReference)
        {
            Fail("Reference-return aliases require explicit C++ alias storage lowering.");
            return {};
        }
        if (Exec(p.Type) && !p.IsOutput)
            continue;
        if (comma)
            out.Append(", ");
        comma = true;
        if (Exec(p.Type))
        {
            out.Append("void (*");
            out.Append(ParameterName(p).CStr());
            out.Append(")()");
            continue;
        }
        out.Append(QualifiedType(p.Type, p.IsReadOnly).CStr());
        if (p.IsReference || p.IsOutput)
            out.Append("&");
        out.Append(" ");
        out.Append(ParameterName(p).CStr());
    }
    out.Append(")");
    return out;
}

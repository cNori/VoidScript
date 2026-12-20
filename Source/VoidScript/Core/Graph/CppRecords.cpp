#include "Internal/CppBackend.h"

auto CppGenerator::Backend::FormatInitializer(const TypeInfo& input,
                                              const VariableDeclaration::Value* value,
                                              bool typedArray) -> Text
{
    const auto type = Resolve(input);
    VariableDeclaration::Value textInitializer;
    Text textError;
    if (!CompositeInitializer::NormalizeText(type, value, textInitializer, value, textError))
    {
        Fail(textError.CStr());
        return {};
    }
    if (!type.Format && type.IsArray())
    {
        if (!value)
            return Text("{}");
        if (!value->IsArray)
        {
            Fail("Fixed scalar arrays require [...] initializers.");
            return {};
        }
        auto element = type;
        element.ArrayShape.Clear();
        Text result = typedArray ? Type(type) : Text();
        result.Append("{");
        for (size_t n = 0; n < value->Elements.Count(); ++n)
        {
            if (n)
                result.Append(",");
            result.Append(FormatInitializer(element, value->Elements[n].Get()));
        }
        result.Append("}");
        return result;
    }
    if (!value)
    {
        Text result = Type(type);
        result.Append("{}");
        return result;
    }
    if (type.Format)
    {
        const auto& tree = *type.Format;
        const auto& node = tree.Nodes[tree.Root];
        Text result = Type(type);
        if (node.Form == TypeFormat::Kind::Array)
        {
            if (!value->IsArray && !(value->IsGroup && CompositeInitializer::SingleFieldArray(tree, tree.Root)))
            {
                Fail("Composite arrays require [...] initializers.");
                return {};
            }
            CompositeInitializer::Values elements;
            Text error;
            if (!CompositeInitializer::Expand(tree, tree.Root, *value, elements, error))
            {
                Fail(error.CStr());
                return {};
            }
            size_t count = 0;
            if (!tree.FixedCount(tree.Root, count) || (count && elements.Count() > count))
            {
                Fail("Invalid composite array initializer extent.");
                return {};
            }
            if (!elements.Count())
            {
                result.Append("{}");
                return result;
            }
            result.Append("::Values(");
            for (size_t n = 0; n < elements.Count(); ++n)
            {
                if (n)
                    result.Append(",");
                result.Append(FormatInitializer(tree.SubType(node.Element), elements[n], true));
            }
            result.Append(")");
            return result;
        }
        if ((!value->IsGroup && node.Members.Count() != 1) ||
            (value->IsGroup && value->Elements.Count() > node.Members.Count()))
        {
            Fail("Composite groups require {...} initializers in member order.");
            return {};
        }
        result.Append("{");
        for (size_t n = 0; n < node.Members.Count(); ++n)
        {
            if (n)
                result.Append(",");
            result.Append(FormatInitializer(tree.SubType(node.Members[n].Type),
                                            CompositeInitializer::MemberValue(node, value, n)));
        }
        result.Append("}");
        return result;
    }
    if (type.Type == K::Struct)
    {
        const auto* record = Container(type.Name);
        if (!record || !value->IsGroup || value->Elements.Count() > record->Fields.Count())
        {
            Fail("Invalid nominal struct initializer.");
            return {};
        }
        const size_t count = record->Fields.Count();
        if (UnionRecord(*record))
        {
            Fail("Union-containing values use default construction followed by explicit field writes.");
            return {};
        }
        Text result = Type(type);
        result.Append("{");
        for (size_t n = 0; n < count; ++n)
        {
            if (n)
                result.Append(",");
            const auto& field = record->Fields[n];
            const auto* initial = n < value->Elements.Count() ? value->Elements[n].Get()
                                  : field.Declaration && field.Declaration->HasDefault
                                      ? field.Declaration->Default.Get()
                                      : nullptr;
            result.Append(FormatInitializer(field.Type, initial));
        }
        result.Append("}");
        return result;
    }
    P literal;
    for (const auto& token : value->Tokens)
        if (!token.IsTrivia())
            literal.ParamiterText.Append(token.text);
    if (type.IsWildcard())
    {
        TypeInfo actual;
        if (!AssemblyValidator::TryLiteralType(literal.ParamiterText, actual))
        {
            Fail("Wildcard initializer requires a scalar literal.");
            return {};
        }
        literal.DefincionType = actual;
        Text result("vs_make_wildcard(");
        result.Append(actual.Type == K::Boolean ? Cast("bool", Literal(literal)) : Literal(literal));
        result.Append(",\"");
        result.Append(actual.Name);
        result.Append("\")");
        return result;
    }
    literal.DefincionType = type;
    if (type.Type == K::Enum)
    {
        MemoryLayout::Info layout;
        if (!MemoryLayout::Get(type, &Symbols, nullptr, layout))
        {
            Fail("Enum layout unavailable.");
            return {};
        }
        literal.DefincionType = layout.Primitive;
    }
    return Literal(literal);
}

auto CppGenerator::Backend::PayloadName(const NodeLowerer::Data& d) -> Text
{
    for (const auto& field : d.Fields)
        if (field.Name.Equals(Text("Data")))
            return Text("__Payload");
    return Text("Data");
}

auto CppGenerator::Backend::UnionRecord(const NodeLowerer::Data& d) -> bool
{
    const auto* structure = dynamic_cast<const StructDeclaration*>(d.Declaration);
    return structure && structure->IsUnion;
}

auto CppGenerator::Backend::RecordDefinition(const NodeLowerer::Data& d) -> bool
{
    TypeInfo builtin;
    if (TypeInfo::TryBuiltin(d.Name.CStr(), builtin))
        return true;
    if (d.Declaration && d.Declaration->IsSyntheticFormat)
    {
        Type(d.Declaration->CompilerValueType);
        DefinedRecords.Add(d.Name);
        return Error.IsEmpty();
    }
    for (const auto& record : DefinedRecords)
        if (record.Equals(d.Name))
            return true;
    for (const auto& record : ActiveRecords)
        if (record.Equals(d.Name))
            return Fail("Recursive by-value native record layout.");
    ActiveRecords.Add(d.Name);
    const bool primary = GenericArray(d);
    const auto baseName = TemplateBase(d);

    if (Closed(d))
        for (const auto& argument : d.Declaration->ClosedTemplate->Arguments)
            if (argument.IsType)
            {
                Type(argument.Type);
                const auto type = Resolve(argument.Type);
                if (const auto* dependency = Container(type.Name))
                    if (NativeName(dependency->Declaration).IsEmpty() &&
                        (dependency->Kind == IContainer::ContainerKind::Graph ||
                         dependency->Kind == IContainer::ContainerKind::Struct))
                        if (!RecordDefinition(*dependency))
                            return false;
            }
    if (primary)
    {
        for (const auto& existing : DefinedPrimaryTemplates)
            if (existing.Equals(baseName))
            {
                DefinedRecords.Add(d.Name);
                ActiveRecords.RemoveAt(ActiveRecords.Count() - 1);
                return true;
            }
        if (!d.Declaration->RuntimeTemplateFallback)
            for (const auto& candidate : Module.Containers)
                if (candidate.Declaration && candidate.Declaration->RuntimeTemplateFallback &&
                    TemplateBase(candidate).Equals(baseName))
                {
                    if (!RecordDefinition(candidate))
                        return false;
                    DefinedRecords.Add(d.Name);
                    ActiveRecords.RemoveAt(ActiveRecords.Count() - 1);
                    return true;
                }
    }
    // Inline member bodies require complete types for their local storage,
    // even when those types are not persistent fields of the graph.
    for (size_t n = 0; n < Programs.Count(); ++n)
        if (Keep[n] && Programs[n].Owner.Equals(d.Name))
            for (const auto& slot : Programs[n].Slots)
            {
                const auto type = FunctionLookup(Symbols, Programs[n].Declaration).ResolveType(slot.Type);
                const auto* dependency = Container(type.Name);
                if (dependency && dependency != &d && NativeName(dependency->Declaration).IsEmpty() &&
                    (dependency->Kind == IContainer::ContainerKind::Graph ||
                     dependency->Kind == IContainer::ContainerKind::Struct))
                    if (!RecordDefinition(*dependency))
                        return false;
            }
    Text definition;
    if (Closed(d))
        definition.Append(primary ? TemplateHeader(d) : Text("template<>\n"));
    definition.Append(d.IsExported ? "struct VS_EXPORT " : "struct ");
    definition.Append(primary ? baseName : RecordName(d.Name));
    if (d.Kind == IContainer::ContainerKind::Graph)
    {
        definition.Append("\n{\n    struct ");
        definition.Append(PayloadName(d));
    }
    if (d.Kind == IContainer::ContainerKind::Graph)
    {
        bool first = true;
        for (const auto& declaredBase : d.Bases)
        {
            const auto base = FunctionLookup(Symbols, d.Declaration).ResolveType(declaredBase);
            const auto* parent = Container(base.Name);
            if (!parent)
            {
                Fail("Unresolved graph base; include its generated declaration before C++ generation: ");
                Error.Append(declaredBase.Name);
                return false;
            }
            const auto native = NativeName(parent->Declaration);
            if (parent->Kind == IContainer::ContainerKind::Interface)
                continue;
            if (native.IsEmpty() && parent->Kind != IContainer::ContainerKind::Graph)
                return Fail("Graph extension requires a graph/native class base.");
            if (native.IsEmpty() && !RecordDefinition(*parent))
                return false;
            if (parent->Declaration)
                for (const auto& section : parent->Declaration->Attributes)
                    for (const auto& attr : section.Attributes)
                        if (attr.Name.Equals(Text("NativeCppHeader")))
                            for (const auto& token : attr.Arguments)
                                if (token.text.Length() > 1 && token.text[0] == '"')
                                {
                                    Text header("#include ");
                                    header.Append(token.text);
                                    header.Append("\n");
                                    bool known = false;
                                    for (const auto& existing : Headers)
                                        if (existing.Equals(header))
                                            known = true;
                                    if (!known)
                                        Headers.Add(header);
                                }
            definition.Append(first ? " : public " : ", public ");
            first = false;
            if (native.Length())
            {
                definition.Append("::");
                definition.Append(native);
            }
            else
            {
                definition.Append(RecordName(parent->Name));
                definition.Append("::Data");
            }
        }
    }
    definition.Append(d.Kind == IContainer::ContainerKind::Graph ? "\n    {\n" : "\n{\n");
    if (d.Kind == IContainer::ContainerKind::Graph && !Options.NativeLifetimePolicy.IsEmpty() &&
        !DirectNativeBase(d).IsEmpty())
    {
        definition.Append("        template<class T>using __ve_native_lifetime=");
        definition.Append(Options.NativeLifetimePolicy);
        definition.Append("<T>;\n");
        Text header("#include \"");
        header.Append(Options.NativeLifetimeHeader);
        header.Append("\"\n");
        bool known = false;
        for (const auto& h : Headers)
            if (h.Equals(header))
                known = true;
        if (!known)
            Headers.Add(header);
    }
    if (d.Kind == IContainer::ContainerKind::Graph)
    {
        size_t nativeBases = 0;
        Text native;
        for (const auto& base : d.Bases)
        {
            const auto type = FunctionLookup(Symbols, d.Declaration).ResolveType(base);
            const auto* parent = Container(type.Name);
            if (parent)
            {
                const auto name = NativeName(parent->Declaration);
                if (name.Length())
                {
                    native = name;
                    ++nativeBases;
                }
            }
        }
        if (nativeBases == 1)
        {
            Text shortName = native;
            size_t at = shortName.Length();
            while (at && shortName[at - 1] != ':')
                --at;
            shortName = shortName.Substring(at);
            definition.Append("        using ::");
            definition.Append(native);
            definition.Append("::");
            definition.Append(shortName);
            definition.Append(";\n");
        }
        bool nativeCopy = false;
        for (const auto& function : Programs)
            if (function.Owner.Equals(d.Name) && Marked(function, "NativeCppCopyConstructor"))
                nativeCopy = true;
        bool nativeDefault = false;
        for (const auto& function : Programs)
            if (function.Owner.Equals(d.Name) && Marked(function, "NativeCppConstructor") &&
                !function.Parameters.Count())
                nativeDefault = true;
        if (nativeDefault && nativeBases == 1)
        {
            definition.Append("        ");
            definition.Append(PayloadName(d));
            definition.Append("()=default;\n");
        }
        if (nativeCopy && nativeBases == 1)
        {
            definition.Append("        explicit ");
            definition.Append(PayloadName(d));
            definition.Append("(const ::");
            definition.Append(native);
            definition.Append("& source) : ::");
            definition.Append(native);
            definition.Append("(source) {}\n");
        }
        for (size_t n = 0; n < Programs.Count(); ++n)
            if (Programs[n].Owner.Equals(d.Name) && NativeConstructor(Programs[n]) && nativeBases != 1)
                return Fail("NativeCppConstructor requires exactly one direct native class base.");
    }
    if (d.Kind == IContainer::ContainerKind::Graph)
    {
        definition.Append("        ~");
        definition.Append(PayloadName(d));
        definition.Append(primary ? "()=default;\n" : "();\n");
    }
    size_t activeUnion = 0;
    for (const auto& field : d.Fields)
    {
        const size_t group = field.Declaration ? field.Declaration->UnionGroup : 0;
        if (group != activeUnion)
        {
            if (activeUnion)
                definition.Append("    };\n");
            if (group)
                definition.Append("    union\n    {\n");
            activeUnion = group;
        }
        const auto resolved = Resolve(field.Type);
        if (resolved.Type == K::Graph && !resolved.IsArray() && !resolved.Format)
        {
            const auto* dependency = Container(resolved.Name);
            if (dependency && !NativeName(dependency->Declaration).Length() && !RecordDefinition(*dependency))
                return false;
        }
        definition.Append(d.Kind == IContainer::ContainerKind::Graph || group ? "        " : "    ");
        definition.Append(QualifiedType(field.Type, field.IsReadOnly && !LiteralBaseStorage(d, field)));
        definition.Append(" ");
        definition.Append(Name(field.Name));
        if (!group)
            definition.Append(Initializer(field));
        definition.Append(";\n");
    }
    if (activeUnion)
        definition.Append("    };\n");
    if (d.Kind == IContainer::ContainerKind::Graph)
    {
        definition.Append("    };\n");
        if (!PayloadName(d).Equals(Text("Data")))
            definition.Append("    using Data=__Payload;\n");
        definition.Append(primary ? "\n    static const VE_TypeInfo& GetTypeInfo(){return vs_graph_type<"
                                  : "\n    static const VE_TypeInfo& GetTypeInfo();\n");
        if (primary)
        {
            definition.Append(GenericSelf(d));
            definition.Append(">();}\n");
        }
        definition.Append(
            "    static const VE_VTable& GetVTable(){return *GetTypeInfo().VTable;}\n    VE_EventTable& GetEvents(){return VoidScriptRuntime::GraphObjectStorage::Events(__Object);}\n    VE_RuntimeObject<VE_Graph<Data>> __Object{vs_graph_type<");
        definition.Append(RecordName(d.Name));
        definition.Append(">(),{}};\n");
        definition.Append("    static ");
        definition.Append(baseName);
        definition.Append(" __ve_null(){return ");
        definition.Append(baseName);
        definition.Append("(vs_null_graph); }\n");
        if (!GraphDestroy(d.Name).Equals(Text("nullptr")))
        {
            definition.Append("    static void __ve_release(VE_RuntimeObject<VE_Graph<Data>> object)\n    {\n        ");
            definition.Append(baseName);
            definition.Append(" view(vs_null_graph);view.__Object=object;view.Destroy();\n    }\n");
        }
    }
    if (UnionRecord(d))
    {
        definition.Append("    ");
        definition.Append(primary ? baseName : RecordName(d.Name));
        definition.Append("()");
        size_t previousGroup = 0;
        bool first = true;
        for (const auto& field : d.Fields)
            if (field.Declaration && field.Declaration->UnionGroup && field.Declaration->UnionGroup != previousGroup)
            {
                previousGroup = field.Declaration->UnionGroup;
                definition.Append(first ? " : " : ", ");
                first = false;
                definition.Append(Name(field.Name));
                definition.Append("{}");
            }
        definition.Append(" {}\n");
    }
    const auto* previous = PrimaryRecord;
    PrimaryRecord = primary ? &d : nullptr;
    if (d.Kind == IContainer::ContainerKind::Graph)
        definition.Append(GraphCppLifecycle(d));
    else
        definition.Append("    static const VE_TypeInfo& GetTypeInfo();\n");
    bool buffer = false;
    if (d.Kind == IContainer::ContainerKind::Graph)
        for (size_t n = 0; n < Programs.Count(); ++n)
            if (Keep[n] && Programs[n].ReceiverType.Length() && Programs[n].Owner.Equals(d.Name))
            {
                if (primary && GraphConstructor(Programs[n]) && Programs[n].Parameters.Count())
                {
                    if (buffer)
                        continue;
                    buffer = true;
                }
                definition.Append(primary ? LiftArrayMember(d, n) : GraphMemberBodies[n]);
            }
    PrimaryRecord = previous;
    definition.Append("};\n\n");
    if (primary)
    {
        definition = LiftArrayText(d, definition);
        DefinedPrimaryTemplates.Add(baseName);
    }
    FormatDefinitions.Append(definition);
    DefinedRecords.Add(d.Name);
    ActiveRecords.RemoveAt(ActiveRecords.Count() - 1);
    return Error.IsEmpty();
}

auto CppGenerator::Backend::Initializer(const AssemblyProgram::Field& field) -> Text
{
    if (field.Declaration && field.Declaration->Construct)
    {
        const auto& create = *field.Declaration->Construct;
        const auto type = Resolve(field.Type);
        const auto* record = Container(type.Name);
        if (!record)
        {
            Fail("Missing array implementation declaration.");
            return {};
        }
        size_t target = None;
        for (size_t n = 0; n < Programs.Count(); ++n)
            if (Programs[n].Owner.Equals(type.Name) && Programs[n].Name.Equals(create.ConstructorName))
            {
                target = n;
                break;
            }
        if (target == None || Programs[target].Parameters.Count() != 1)
        {
            Fail("Missing captured array constructor.");
            return {};
        }
        Text key("construct_");
        key.Append(field.Owner);
        key.Append("_");
        key.Append(field.Name);
        Text factory = Name(key);
        const auto valueType = Type(type);
        FactoryDeclarations.Append("static ");
        FactoryDeclarations.Append(valueType);
        FactoryDeclarations.Append(" ");
        FactoryDeclarations.Append(factory);
        FactoryDeclarations.Append("();\n");
        Text body("static ");
        body.Append(valueType);
        body.Append(" ");
        body.Append(factory);
        body.Append("()\n{\n    ");
        body.Append(valueType);
        body.Append(" result(vs_null_graph);\n    auto buffer=");
        body.Append(FormatInitializer(create.BufferType, create.Initializer.Get()));
        body.Append(";\n    ");
        body.Append("result.");
        body.Append(MemberNames[target]);
        body.Append("(");
        if (Programs[target].Parameters[0].Type.Format)
            body.Append("buffer");
        else
        {
            const auto& tree = *create.BufferType.Format;
            auto element = tree.SubType(tree.Nodes[tree.Root].Element);
            size_t count = 0;
            if (!tree.FixedCount(tree.Root, count))
            {
                Fail("Unresolved array buffer count.");
                return {};
            }
            body.Append("*reinterpret_cast<const vs_array<");
            body.Append(Type(element));
            body.Append(",");
            body.Append(Number(count));
            body.Append(">*>(buffer.Data)");
        }
        body.Append(");\n    return result;\n}\n");
        FactoryDefinitions.Append(body);
        Text result(" = ");
        result.Append(factory);
        result.Append("()");
        return result;
    }
    if (!field.Type.Format && !field.Type.IsArray() && Resolve(field.Type).Type == K::Graph &&
        (!field.Declaration || !field.Declaration->HasDefault))
    {
        return Text("{vs_null_graph}");
    }
    if (field.Type.Format || Resolve(field.Type).Type == K::Struct)
    {
        Text value(" = ");
        value.Append(FormatInitializer(
            Resolve(field.Type),
            field.Declaration && field.Declaration->HasDefault ? field.Declaration->Default.Get() : nullptr));
        return value;
    }
    if (!field.Declaration || !field.Declaration->HasDefault || !field.Declaration->Default)
        return Text("{}");
    if (field.Type.IsArray())
    {
        Text value("=");
        for (const auto& token : field.Declaration->Default->Tokens)
            if (!token.IsTrivia())
                value.Append(token.text.Equals(Text("["))   ? "{"
                             : token.text.Equals(Text("]")) ? "}"
                                                            : token.text.CStr());
        return value;
    }
    P p;
    p.DefincionType = Resolve(field.Type);
    p.Operand = I::OperandKind::Value;
    for (const auto& token : field.Declaration->Default->Tokens)
        if (!token.IsTrivia())
            p.ParamiterText.Append(token.text.CStr());
    Text out(" = ");
    out.Append(Literal(p).CStr());
    return out;
}

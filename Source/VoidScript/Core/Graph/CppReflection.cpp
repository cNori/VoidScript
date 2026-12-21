#include "Internal/CppBackend.h"

auto CppGenerator::Backend::Quote(const Text& value) -> Text
{
    Text result("\"");
    for (size_t n = 0; n < value.Length(); ++n)
    {
        const unsigned char c = static_cast<unsigned char>(value[n]);
        if (c == '\\')
            result.Append("\\\\");
        else if (c == '\"')
            result.Append("\\\"");
        else if (c == '\n')
            result.Append("\\n");
        else if (c == '\r')
            result.Append("\\r");
        else if (c == '\t')
            result.Append("\\t");
        else if (c < 32 || c >= 127)
        {
            char octal[5];
            snprintf(octal, sizeof(octal), "\\%03o", c);
            result.Append(octal);
        }
        else
            result.Append(reinterpret_cast<const char*>(&c), 1);
    }
    result.Append("\"");
    return result;
}

auto CppGenerator::Backend::TokenText(const VEUtils::Array<Tokenizer::Token>& tokens) -> Text
{
    Text text;
    for (const auto& token : tokens)
        if (token.kind != Tokenizer::Token::EndOfFile)
            text.Append(token.text);
    return text;
}

auto CppGenerator::Backend::ReflectionName(size_t index) const -> Text
{
    Text name("vs_type_");
    name.Append(Number(index));
    return name;
}

auto CppGenerator::Backend::ReflectionPointer(size_t index) const -> Text
{
    Text name("&");
    name.Append(ReflectionName(index));
    return name;
}

auto CppGenerator::Backend::ReflectionView(const Text& name, size_t count) const -> Text
{
    if (!count)
        return Text("{}");
    Text result("{");
    result.Append(name);
    result.Append(",");
    result.Append(Number(count));
    result.Append("}");
    return result;
}

auto CppGenerator::Backend::ReflectionKey(const TypeInfo& type) const -> Text
{
    Text key = Number(size_t(type.Type));
    key.Append(type.IsLiteralType && !type.Format ? ":literal:" : ":");
    if (type.Format)
        key.Append(type.Format->Nodes[type.Format->Root].Key);
    else
    {
        key.Append(type.Name);
        key.Append(type.ArrayShape);
    }
    return key;
}

auto CppGenerator::Backend::ReflectType(const TypeInfo& input, const IContainer* scope) -> size_t
{
    auto type = FunctionLookup(Symbols, scope).ResolveType(input);
    if (input.Type == K::Library)
        type = input;
    Text key = ReflectionKey(type);
    for (size_t n = 0; n < ReflectionKeys.Count(); ++n)
        if (ReflectionKeys[n].Equals(key))
            return n;
    const size_t index = ReflectionTypes.Count();
    ReflectionTypes.Add(type);
    ReflectionKeys.Add(key);
    return index;
}

auto CppGenerator::Backend::ReflectAttributes(const VEUtils::Array<Source::AttributeSection>& sections) -> Text
{
    size_t count = 0;
    for (const auto& section : sections)
        count += section.Attributes.Count();
    if (!count)
        return Text("{}");
    Text name("vs_attributes_");
    name.Append(Number(ReflectionSerial++));
    ReflectionStorage.Append("static const VE_TypeInfo::Attribute ");
    ReflectionStorage.Append(name);
    ReflectionStorage.Append("[]={\n");
    for (const auto& section : sections)
        for (const auto& attr : section.Attributes)
        {
            ReflectionStorage.Append("    {");
            ReflectionStorage.Append(Quote(attr.Name));
            ReflectionStorage.Append(",");
            ReflectionStorage.Append(Quote(section.TargetName));
            ReflectionStorage.Append(",");
            ReflectionStorage.Append(Quote(TokenText(attr.Arguments)));
            ReflectionStorage.Append(attr.HasArgumentList ? ",true},\n" : ",false},\n");
        }
    ReflectionStorage.Append("};\n");
    return ReflectionView(name, count);
}

auto CppGenerator::Backend::ReflectUse(const TypeInfo& type, bool readOnly, bool reference, const IContainer* scope)
    -> Text
{
    Text result("{");
    result.Append(ReflectionPointer(ReflectType(type, scope)));
    result.Append(",");
    result.Append(Number((readOnly ? 1 : 0) | (reference ? 2 : 0)));
    result.Append("}");
    return result;
}

auto CppGenerator::Backend::ReflectInvoker(size_t index) -> Text
{
    const auto& f = Programs[index];
    if (GraphLifecycle(f) || f.IsAsync ||
        (f.CompilerValueOperation == unsigned(IContainer::ValueOperation::Equals) && f.Name.Equals(Text("Equles"))))
        return Text("nullptr");
    Text name("vs_event_target_");
    name.Append(Number(index));
    Text thunk("static bool ");
    thunk.Append(name);
    thunk.Append("(void* context,void* const* args,size_t count)\n{\n");
    size_t count = 0;
    for (const auto& p : f.Parameters)
        if (!(Exec(p.Type) && !p.IsOutput))
            ++count;
    thunk.Append("    if(count!=");
    thunk.Append(Number(count));
    thunk.Append(" || (count&&!args))return false;\n    for(size_t n=0;n<count;++n)if(!args[n])return false;\n");
    if (f.ReceiverType.Length())
    {
        thunk.Append(
            "    auto* nativeReceiver=static_cast<const VE_NativeReceiver*>(context);\n    if(!nativeReceiver || !nativeReceiver->Type || nativeReceiver->Type->Id!=");
        thunk.Append(RecordName(f.Owner));
        thunk.Append("::GetTypeInfo().Id)return false;\n    ");
        thunk.Append(RecordName(f.Owner));
        thunk.Append(
            " receiver(vs_null_graph);\n    receiver.__Object.__Data.__Sharded=static_cast<decltype(receiver.__Object.__Data.__Sharded)>(nativeReceiver->Data);\n    struct Borrow { ");
        thunk.Append(RecordName(f.Owner));
        thunk.Append(
            "& Object;~Borrow(){Object.__Object.__Data.__Sharded=nullptr;} } borrow{receiver};\n    if(!VoidScriptRuntime::GraphObjectStorage::Valid(receiver.__Object))return false;\n    receiver.");
        thunk.Append(MemberNames[index]);
    }
    else
    {
        thunk.Append("    (void)context;\n    ");
        thunk.Append(Names[index]);
    }
    thunk.Append("(");
    size_t argument = 0;
    for (const auto& p : f.Parameters)
    {
        if (Exec(p.Type) && !p.IsOutput)
            continue;
        if (argument)
            thunk.Append(",");
        thunk.Append("*static_cast<");
        if (Exec(p.Type))
            thunk.Append("void(**)()");
        else
        {
            thunk.Append(QualifiedType(p.Type, p.IsReadOnly));
            thunk.Append("*");
        }
        thunk.Append(">(args[");
        thunk.Append(Number(argument++));
        thunk.Append("])");
    }
    thunk.Append(");\n    return true;\n}\n");
    ReflectionStorage.Append(thunk);
    return name;
}

auto CppGenerator::Backend::ReflectNodes(const Text& owner) -> Text
{
    for (size_t n = 0; n < ReflectedNodeOwners.Count(); ++n)
        if (ReflectedNodeOwners[n].Equals(owner))
            return ReflectedNodeViews[n];
    Text rows;
    size_t count = 0;
    for (size_t n = 0; n < Programs.Count(); ++n)
        if (Keep[n] && Programs[n].Owner.Equals(owner))
        {
            const auto& function = Programs[n];
            const auto* node = function.Declaration;
            const Text attrs = node ? ReflectAttributes(node->Attributes) : Text("{}");
            Text params;
            size_t parameterCount = 0;
            Text signature = owner;
            signature.Append(".");
            signature.Append(function.Name);
            signature.Append("(");
            for (const auto& parameter : function.Parameters)
            {
                if (parameterCount++)
                    signature.Append(",");
                signature.Append(parameter.IsOutput ? "out " : "in ");
                if (parameter.IsReadOnly)
                    signature.Append("const ");
                signature.Append(parameter.Type.Name);
                signature.Append(parameter.Type.ArrayShape);
                if (parameter.IsReference)
                    signature.Append("&");
                const auto parameterAttrs = ReflectAttributes(parameter.Attributes);
                params.Append("    {");
                params.Append(Quote(parameter.Name));
                params.Append(",");
                params.Append(ReflectUse(parameter.Type, parameter.IsReadOnly, parameter.IsReference, node));
                params.Append(parameter.IsOutput ? ",VE_TypeInfo::Direction::Out," : ",VE_TypeInfo::Direction::In,");
                params.Append(parameter.HasDefault ? Quote(parameter.Default) : Text("nullptr"));
                params.Append(",");
                params.Append(parameterAttrs);
                params.Append("},\n");
            }
            signature.Append(")");
            Text parameterName("vs_parameters_");
            parameterName.Append(Number(n));
            if (parameterCount)
            {
                ReflectionStorage.Append("static const VE_TypeInfo::Parameter ");
                ReflectionStorage.Append(parameterName);
                ReflectionStorage.Append("[]={\n");
                ReflectionStorage.Append(params);
                ReflectionStorage.Append("};\n");
            }
            const bool instance = function.ReceiverType.Length() != 0;
            Text pointer("void (");
            if (instance)
            {
                pointer.Append(RecordName(function.Owner));
                pointer.Append("::");
            }
            pointer.Append("*)(");
            bool comma = false;
            if (function.ReceiverType.Length() && !instance)
            {
                TypeInfo receiver = TypeInfo::FromName(function.Owner.CStr());
                pointer.Append(Type(receiver));
                comma = true;
            }
            for (const auto& parameter : function.Parameters)
            {
                if (Exec(parameter.Type) && !parameter.IsOutput)
                    continue;
                if (comma)
                    pointer.Append(",");
                comma = true;
                if (Exec(parameter.Type))
                    pointer.Append("void(*)()");
                else
                {
                    pointer.Append(QualifiedType(parameter.Type, parameter.IsReadOnly));
                    if (parameter.IsReference || parameter.IsOutput)
                        pointer.Append("&");
                }
            }
            pointer.Append(")");
            Text handle("vs_node_handle_");
            handle.Append(Number(n));
            ReflectionStorage.Append("static auto ");
            ReflectionStorage.Append(handle);
            ReflectionStorage.Append("=static_cast<");
            ReflectionStorage.Append(pointer);
            ReflectionStorage.Append(">(&");
            ReflectionStorage.Append(Names[n]);
            ReflectionStorage.Append(");\n");
            const auto invoker = ReflectInvoker(n);
            rows.Append("    {");
            rows.Append(Quote(function.Name));
            rows.Append(",");
            rows.Append(Quote(signature));
            rows.Append(",static_cast<VE_TypeInfo::NodeKind>(");
            rows.Append(Number(node ? size_t(node->Type) : 0));
            rows.Append("),static_cast<VE_TypeInfo::Execution>(");
            rows.Append(Number(node ? size_t(node->GetExecutionKind()) : 1));
            rows.Append("),static_cast<VE_TypeInfo::Access>(");
            rows.Append(Number(node ? size_t(node->Accessibility) : 0));
            rows.Append(function.IsAsync ? "),true," : "),false,");
            rows.Append(ReflectionView(parameterName, parameterCount));
            rows.Append(",");
            rows.Append(attrs);
            rows.Append(",&");
            rows.Append(handle);
            rows.Append(",sizeof(");
            rows.Append(handle);
            rows.Append(instance ? "),true," : "),false,");
            rows.Append(invoker);
            rows.Append(",");
            if (instance)
            {
                TypeInfo receiver = TypeInfo::FromName(function.Owner.CStr());
                rows.Append(ReflectionPointer(ReflectType(receiver)));
            }
            else
                rows.Append("nullptr");
            rows.Append("},\n");
            ++count;
        }
    // Events are function-pointer declarations. Reflection must not fabricate a body.
    for (const auto& event : Module.Events)
        if (event.Owner.Equals(owner))
        {
            const auto* node = static_cast<const NodeDeclaration*>(event.Declaration.Get());
            Text params;
            size_t parameterCount = 0;
            Text signature = owner;
            signature.Append(".");
            signature.Append(node->Name);
            signature.Append("(");
            for (size_t p = 0; p < node->Pins.Count(); ++p)
            {
                const auto* pin = node->GetPin(p);
                const auto attrs = ReflectAttributes(pin->Attributes);
                if (parameterCount++)
                    signature.Append(",");
                signature.Append(pin->Flow == VariableDeclaration::Direction::Out ? "out " : "in ");
                if (pin->IsConst)
                    signature.Append("const ");
                signature.Append(pin->DeclaredType.Name);
                signature.Append(pin->DeclaredType.ArrayShape);
                if (pin->IsReference)
                    signature.Append("&");
                params.Append("    {");
                params.Append(Quote(pin->Name));
                params.Append(",");
                params.Append(ReflectUse(pin->DeclaredType, pin->IsConst, pin->IsReference, node));
                params.Append(pin->Flow == VariableDeclaration::Direction::Out ? ",VE_TypeInfo::Direction::Out,"
                                                                               : ",VE_TypeInfo::Direction::In,");
                params.Append(pin->HasDefault && pin->Default ? Quote(TokenText(pin->Default->Tokens))
                                                              : Text("nullptr"));
                params.Append(",");
                params.Append(attrs);
                params.Append("},\n");
            }
            signature.Append(")");
            Text name("vs_event_parameters_");
            name.Append(Number(ReflectionSerial++));
            if (parameterCount)
            {
                ReflectionStorage.Append("static const VE_TypeInfo::Parameter ");
                ReflectionStorage.Append(name);
                ReflectionStorage.Append("[]={\n");
                ReflectionStorage.Append(params);
                ReflectionStorage.Append("};\n");
            }
            const auto attrs = ReflectAttributes(node->Attributes);
            rows.Append("    {");
            rows.Append(Quote(node->Name));
            rows.Append(",");
            rows.Append(Quote(signature));
            rows.Append(node->Type == NodeDeclaration::Event ? ",VE_TypeInfo::NodeKind::Event,static_cast<VE_TypeInfo::Execution>("
                                                          : ",VE_TypeInfo::NodeKind::Node,static_cast<VE_TypeInfo::Execution>(");
            rows.Append(Number(size_t(node->GetExecutionKind())));
            rows.Append("),static_cast<VE_TypeInfo::Access>(");
            rows.Append(Number(size_t(node->Accessibility)));
            rows.Append("),false,");
            rows.Append(ReflectionView(name, parameterCount));
            rows.Append(",");
            rows.Append(attrs);
            rows.Append(",nullptr,0},\n");
            ++count;
        }
    if (!count)
        return Text("{}");
    Text name("vs_nodes_");
    name.Append(Number(ReflectionSerial++));
    ReflectionStorage.Append("static const VE_TypeInfo::Node ");
    ReflectionStorage.Append(name);
    ReflectionStorage.Append("[]={\n");
    ReflectionStorage.Append(rows);
    ReflectionStorage.Append("};\n");
    const auto view = ReflectionView(name, count);
    ReflectedNodeOwners.Add(owner);
    ReflectedNodeViews.Add(view);
    return view;
}

auto CppGenerator::Backend::EmitReflection(Text& output) -> bool
{
    for (const auto& data : Module.Containers)
    {
        if (data.Kind == IContainer::ContainerKind::Graph || data.Kind == IContainer::ContainerKind::Struct)
        {
            TypeInfo builtin;
            bool present = TypeInfo::TryBuiltin(data.Name.CStr(), builtin);
            for (const auto& name : DefinedRecords)
                if (name.Equals(data.Name))
                    present = true;
            if (!present)
                continue;
        }
        TypeInfo type = TypeInfo::FromName(data.Name.CStr());
        if (data.Kind == IContainer::ContainerKind::Library)
            type.Type = K::Library;
        ReflectType(type, data.Declaration);
    }
    for (size_t n = 0; n < Programs.Count(); ++n)
        if (Keep[n] && !Container(Programs[n].Owner))
        {
            TypeInfo scope;
            scope.Type = K::Library;
            scope.Name = Programs[n].Owner;
            ReflectType(scope);
        }
    for (const auto& event : Module.Events)
        if (!Container(event.Owner))
        {
            TypeInfo scope;
            scope.Type = K::Library;
            scope.Name = event.Owner;
            ReflectType(scope);
        }
    Text definitions;
    for (size_t n = 0; n < Programs.Count(); ++n)
    {
        const auto& f = Programs[n];
        if (!Keep[n] || f.CompilerValueOperation != unsigned(IContainer::ValueOperation::Reflection))
            continue;
        const auto name = ValueName(f), type = Type(f.CompilerValueType);
        const auto descriptor = ReflectionPointer(ReflectType(f.CompilerValueType, f.Declaration));
        FactoryDeclarations.Append("static void ");
        FactoryDeclarations.Append(name);
        FactoryDeclarations.Append("(");
        FactoryDeclarations.Append(type);
        FactoryDeclarations.Append(" const&,void*&,void*&);\n");
        definitions.Append("static void ");
        definitions.Append(name);
        definitions.Append("(");
        definitions.Append(type);
        definitions.Append(" const& value,void*& type,void*& data){type=const_cast<VE_TypeInfo*>(");
        definitions.Append(descriptor);
        definitions.Append(");");
        if (f.CompilerValueType.Type == K::Graph && !f.CompilerValueType.IsArray() && !f.CompilerValueType.Format)
            definitions.Append(
                "auto* control=VoidScriptRuntime::SharedGraphControl::FromSlot(reinterpret_cast<void**>(value.__Object.__Data.__Sharded));data=control&&VoidScriptRuntime::SharedGraphControl::Valid(control)?control->Payload:nullptr;");
        else
            definitions.Append("data=const_cast<void*>(static_cast<const void*>(&value));");
        definitions.Append("}\n");
    }
    for (size_t index = 0; index < ReflectionTypes.Count(); ++index)
    {
        const auto type = ReflectionTypes[index];
        const NodeLowerer::Data* data = nullptr;
        if (!type.Format && !type.IsArray() && !type.IsLiteralType)
            for (const auto& candidate : Module.Containers)
                if (candidate.Name.Equals(type.Name) &&
                    ((type.Type == K::Library) == (candidate.Kind == IContainer::ContainerKind::Library)))
                {
                    data = &candidate;
                    break;
                }
        const auto* container = data ? data->Declaration : nullptr;
        const TypeFormat::Node* format = type.Format ? &type.Format->Nodes[type.Format->Root] : nullptr;
        K kind = format                           ? (format->Form == TypeFormat::Kind::Array   ? K::Array
                                                     : format->Form == TypeFormat::Kind::Group ? K::Group
                                                                                               : type.Type)
                 : type.IsArray()                 ? K::Array
                 : type.Name.Equals(Text("exec")) ? K::Exec
                                                  : type.Type;
        Text display = type.Format ? type.Format->Spelling(type.Format->Root) : type.Name;
        if (!type.Format)
        {
            if (type.IsLiteralType)
            {
                Text literal("const ");
                literal.Append(display);
                display = literal;
            }
            display.Append(type.ArrayShape);
        }
        if (container && !container->SpecializationName.IsEmpty())
            display = container->SpecializationName;
        Text attributes = container ? ReflectAttributes(container->Attributes)
                          : format  ? ReflectAttributes(format->Attributes)
                                    : Text("{}");
        Text fields;
        size_t fieldCount = 0;
        Text cppType, size("0"), alignment("0"), payloadSize("0"), payloadAlign("0");
        unsigned flags = 0;
        bool concrete = true;
        if (type.Format)
        {
            for (const auto& node : type.Format->Nodes)
                for (const auto& dim : node.Dimensions)
                    if (dim.IsParameter)
                        concrete = false;
        }
        else
            for (const auto& token : Tokenizer::Tokenize(type.ArrayShape))
                if (token.kind == Tokenizer::Token::Identifier)
                    concrete = false;
        const bool nativeRecord = container && !NativeName(container).IsEmpty();
        if (nativeRecord)
        {
            if (type.NativeSize && type.NativeAlignment)
            {
                size = Number(type.NativeSize);
                alignment = Number(type.NativeAlignment);
                flags |= 1;
            }
        }
        else if (kind != K::Library && kind != K::Interface && kind != K::Exec && kind != K::Unresolved &&
                 !type.IsGenericCategory() && type.Type != K::Half && concrete)
        {
            cppType = Type(type);
            if (!Error.IsEmpty())
                return false;
            size = Text("sizeof(");
            size.Append(cppType);
            size.Append(")");
            alignment = Text("alignof(");
            alignment.Append(cppType);
            alignment.Append(")");
            flags |= 1;
            MemoryLayout::Info layout;
            if (MemoryLayout::Get(type, &Symbols, container, layout) && layout.Managed)
                flags |= 4;
        }
        if (data && data->IsExported)
            flags |= 8;
        if (data && data->Declaration)
            if (const auto* structure = dynamic_cast<const StructDeclaration*>(data->Declaration))
                if (structure->IsUnion)
                    flags |= 16;
        bool record = false;
        if (data &&
            (data->Kind == IContainer::ContainerKind::Graph || data->Kind == IContainer::ContainerKind::Struct) &&
            !nativeRecord && !type.IsBuiltin())
            for (const auto& emitted : DefinedRecords)
                if (emitted.Equals(data->Name))
                    record = true;
        Text payload = cppType;
        if (record && data->Kind == IContainer::ContainerKind::Graph)
        {
            payload = RecordName(data->Name);
            payload.Append("::Data");
            payloadSize = Text("sizeof(");
            payloadSize.Append(payload);
            payloadSize.Append(")");
            payloadAlign = Text("alignof(");
            payloadAlign.Append(payload);
            payloadAlign.Append(")");
            flags |= 2;
        }
        if (record)
        {
            Text alias("vs_payload_");
            alias.Append(Number(index));
            ReflectionStorage.Append("using ");
            ReflectionStorage.Append(alias);
            ReflectionStorage.Append("=");
            ReflectionStorage.Append(payload);
            ReflectionStorage.Append(";\n");
            payload = alias;
        }
        if (format && format->Form == TypeFormat::Kind::Group)
        {
            for (const auto& member : format->Members)
            {
                const auto child = type.Format->SubType(member.Type);
                const auto attrs = ReflectAttributes(member.Attributes);
                fields.Append("    {");
                fields.Append(Quote(member.Name));
                fields.Append(",");
                fields.Append(ReflectUse(child, type.Format->Nodes[member.Type].ReadOnly, false, container));
                fields.Append(",VE_TypeInfo::Access::Public,offsetof(");
                fields.Append(cppType);
                fields.Append(",");
                fields.Append(Name(member.Name));
                fields.Append("),true,nullptr,");
                fields.Append(attrs);
                fields.Append("},\n");
                ++fieldCount;
            }
        }
        else if (data)
            for (const auto& field : data->Fields)
            {
                if (field.IsImplicitLiteral)
                    continue;
                const auto* declaration = field.Declaration;
                const auto attrs = declaration ? ReflectAttributes(declaration->Attributes) : Text("{}");
                fields.Append("    {");
                fields.Append(Quote(declaration ? declaration->Name : field.Name));
                fields.Append(",");
                fields.Append(
                    ReflectUse(field.Type, field.IsReadOnly, declaration && declaration->IsReference, container));
                fields.Append(",static_cast<VE_TypeInfo::Access>(");
                fields.Append(Number(declaration ? size_t(declaration->Accessibility) : 0));
                fields.Append("),");
                if (declaration && declaration->HasNativeField && !declaration->NativeFieldStatic &&
                    !declaration->NativeFieldBit && declaration->NativeFieldOffsetBits >= 0 &&
                    declaration->NativeFieldOffsetBits % 8 == 0)
                {
                    fields.Append(Number(static_cast<size_t>(declaration->NativeFieldOffsetBits / 8)));
                    fields.Append(",true,");
                }
                else if (record && !(declaration && declaration->NativeFieldBit))
                {
                    fields.Append("offsetof(");
                    fields.Append(payload);
                    fields.Append(",");
                    fields.Append(Name(field.Name));
                    fields.Append("),true,");
                }
                else
                    fields.Append("0,false,");
                fields.Append(declaration && declaration->HasDefault && declaration->Default
                                  ? Quote(TokenText(declaration->Default->Tokens))
                                  : Text("nullptr"));
                fields.Append(",");
                fields.Append(attrs);
                if (field.Type.Type == K::Bit)
                {
                    fields.Append(",");
                    fields.Append(declaration && declaration->HasNativeField && declaration->NativeFieldBit &&
                                          declaration->NativeFieldOffsetBits >= 0
                                      ? Number(static_cast<size_t>(declaration->NativeFieldOffsetBits)) : Text("-1"));
                    fields.Append(",");
                    fields.Append(Number(declaration && declaration->HasNativeField && declaration->NativeFieldBit &&
                                                 declaration->NativeFieldBitWidth > 0
                                             ? static_cast<size_t>(declaration->NativeFieldBitWidth)
                                             : field.Type.PackedBitCount()));
                }
                fields.Append("},\n");
                ++fieldCount;
            }
        Text fieldName("vs_fields_");
        fieldName.Append(Number(index));
        if (fieldCount)
        {
            ReflectionStorage.Append("static const VE_TypeInfo::Field ");
            ReflectionStorage.Append(fieldName);
            ReflectionStorage.Append("[]={\n");
            ReflectionStorage.Append(fields);
            ReflectionStorage.Append("};\n");
        }
        Text element("nullptr"), dimensions("{}");
        if (kind == K::Array)
        {
            Text rows;
            size_t count = 0;
            TypeInfo item = type;
            if (format)
            {
                item = type.Format->SubType(format->Element);
                for (const auto& dim : format->Dimensions)
                {
                    rows.Append("    {");
                    rows.Append(Number(size_t(dim.Value)));
                    rows.Append(",");
                    rows.Append(dim.IsParameter ? Quote(dim.Spelling) : Text("nullptr"));
                    rows.Append("},\n");
                    ++count;
                }
            }
            else
            {
                item.ArrayShape.Clear();
                for (const auto& token : Tokenizer::Tokenize(type.ArrayShape))
                    if (token.kind == Tokenizer::Token::Number || token.kind == Tokenizer::Token::Identifier)
                    {
                        rows.Append("    {");
                        rows.Append(token.kind == Tokenizer::Token::Number ? token.text : Text("0"));
                        rows.Append(",");
                        rows.Append(token.kind == Tokenizer::Token::Identifier ? Quote(token.text) : Text("nullptr"));
                        rows.Append("},\n");
                        ++count;
                    }
            }
            element = ReflectionPointer(ReflectType(item, container));
            Text name("vs_dimensions_");
            name.Append(Number(index));
            if (count)
            {
                ReflectionStorage.Append("static const VE_TypeInfo::Dimension ");
                ReflectionStorage.Append(name);
                ReflectionStorage.Append("[]={\n");
                ReflectionStorage.Append(rows);
                ReflectionStorage.Append("};\n");
                dimensions = ReflectionView(name, count);
            }
        }
        Text bases("{}");
        const auto* literal = container ? dynamic_cast<const StructDeclaration*>(container) : nullptr;
        TypeInfo builtinStorage;
        const bool scalarLiteral = literal && literal->HasLiteralBase && !TypeInfo::TryBuiltin(container->Name.CStr(),builtinStorage);
        const bool literalBase = scalarLiteral || (container && !container->CompilerLiteralExtension.Name.IsEmpty());
        if (data && (data->Bases.Count() || literalBase))
        {
            Text rows;
            for (const auto& base : data->Bases)
            {
                rows.Append("    ");
                rows.Append(ReflectUse(base, false, false, container));
                rows.Append(",\n");
            }
            if (literalBase)
            {
                rows.Append("    {");
                rows.Append(ReflectionPointer(ReflectType(
                    scalarLiteral ? literal->LiteralBase : container->CompilerLiteralExtension, container)));
                rows.Append(",VE_TypeInfo::CompilerLiteral},\n");
            }
            Text name("vs_extensions_");
            name.Append(Number(index));
            ReflectionStorage.Append("static const VE_TypeInfo::TypeReference ");
            ReflectionStorage.Append(name);
            ReflectionStorage.Append("[]={\n");
            ReflectionStorage.Append(rows);
            ReflectionStorage.Append("};\n");
            bases = ReflectionView(name, data->Bases.Count() + (literalBase ? 1 : 0));
        }
        Text vtable("nullptr");
        if (kind == K::Graph || kind == K::Interface)
        {
            Text table("vs_vtable_");
            table.Append(Number(index));
            ReflectionStorage.Append("static const VE_VTable ");
            ReflectionStorage.Append(table);
            ReflectionStorage.Append("={&");
            ReflectionStorage.Append(ReflectionName(index));
            ReflectionStorage.Append("};\n");
            vtable = Text("&");
            vtable.Append(table);
        }
        const auto nodes = (data || kind == K::Library) ? ReflectNodes(data ? data->Name : type.Name) : Text("{}");
        definitions.Append("const VE_TypeInfo ");
        definitions.Append(ReflectionName(index));
        definitions.Append("={VE_TypeInfo::Hash(");
        definitions.Append(Quote(ReflectionKeys[index]));
        definitions.Append("),");
        definitions.Append(Quote(display));
        definitions.Append(",static_cast<VE_TypeInfo::Kind>(");
        definitions.Append(Number(size_t(kind)));
        definitions.Append("),");
        definitions.Append(Number(flags));
        definitions.Append(",");
        definitions.Append(size);
        definitions.Append(",");
        definitions.Append(alignment);
        definitions.Append(",");
        definitions.Append(payloadSize);
        definitions.Append(",");
        definitions.Append(payloadAlign);
        definitions.Append(",");
        definitions.Append(element);
        definitions.Append(",");
        definitions.Append(dimensions);
        definitions.Append(",");
        definitions.Append(ReflectionView(fieldName, fieldCount));
        definitions.Append(",");
        definitions.Append(nodes);
        definitions.Append(",");
        definitions.Append(bases);
        definitions.Append(",");
        definitions.Append(attributes);
        definitions.Append(",");
        definitions.Append(vtable);
        definitions.Append("};\n");
    }
    for (size_t n = 0; n < ReflectionTypes.Count(); ++n)
    {
        const auto& type = ReflectionTypes[n];
        if (type.Format || type.IsArray() || type.Type != K::Graph || type.IsGenericCategory())
            continue;
        const auto* record = Container(type.Name);
        if (!record || record->Kind != IContainer::ContainerKind::Graph || !NativeName(record->Declaration).IsEmpty())
            continue;
        Text cpp = RecordName(type.Name);
        GraphTypeDeclarations.Append("template<> const VE_TypeInfo& vs_graph_type<");
        GraphTypeDeclarations.Append(cpp);
        GraphTypeDeclarations.Append(">();\n");
        definitions.Append("template<> const VE_TypeInfo& vs_graph_type<");
        definitions.Append(cpp);
        definitions.Append(">(){return ");
        definitions.Append(ReflectionName(n));
        definitions.Append(";}\n");
    }
    for (size_t n = 0; n < ReflectionTypes.Count(); ++n)
    {
        const auto& type = ReflectionTypes[n];
        if (type.Format || type.IsArray() || type.Type == K::Library)
            continue;
        const auto* record = Container(type.Name);
        if (!record || !NativeName(record->Declaration).IsEmpty())
            continue;
        bool associated = record->Kind == IContainer::ContainerKind::Interface;
        for (const auto& name : DefinedRecords)
            if (name.Equals(type.Name))
                associated = true;
        if (!associated)
            continue;
        definitions.Append("const VE_TypeInfo& ");
        definitions.Append(RecordName(type.Name));
        definitions.Append("::GetTypeInfo(){return ");
        definitions.Append(ReflectionName(n));
        definitions.Append(";}\n");
    }
    for (size_t n = 0; n < ReflectionTypes.Count(); ++n)
    {
        output.Append("extern const VE_TypeInfo ");
        output.Append(ReflectionName(n));
        output.Append(";\n");
    }
    output.Append("extern const VE_TypeInfoModule vs_reflection;\n");
    output.Append(ReflectionStorage);
    output.Append(definitions);
    if (ReflectionTypes.Count())
    {
        output.Append("static const VE_TypeInfo* const vs_type_table[]={\n");
        for (size_t n = 0; n < ReflectionTypes.Count(); ++n)
        {
            output.Append("    ");
            output.Append(ReflectionPointer(n));
            output.Append(",\n");
        }
        output.Append("};\nconst VE_TypeInfoModule vs_reflection={");
        output.Append(ReflectionView(Text("vs_type_table"), ReflectionTypes.Count()));
        output.Append("};\n");
    }
    else
        output.Append("const VE_TypeInfoModule vs_reflection={};\n");
    return Error.IsEmpty();
}

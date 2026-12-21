#include "Internal/SourceParser.h"
#include "TypeFormatParser.h"

auto Source::Parser::ReadMembers(IContainer& container,
                                 VEUtils::Array<Placement>& placements,
                                 size_t first,
                                 size_t end,
                                 VariableDeclaration::Kind fieldKind,
                                 const VEUtils::Array<Token>* inherited,
                                 size_t unionGroup) -> void
{
    auto access = VariableDeclaration::Access::Default;
    size_t cursor = first;
    while (Skip(cursor) < end)
    {
        const size_t start = cursor, significant = Skip(cursor);
        const size_t after = Skip(significant + 1);
        if (Symbol(after, ':') && (Is(significant, "public") || Is(significant, "private") ||
                                   Is(significant, "protected") || Is(significant, "internal")))
        {
            access = Is(significant, "public")      ? VariableDeclaration::Access::Public
                     : Is(significant, "private")   ? VariableDeclaration::Access::Private
                     : Is(significant, "protected") ? VariableDeclaration::Access::Protected
                                                    : VariableDeclaration::Access::Internal;
            cursor = after + 1;
            continue;
        }
        size_t keyword = significant;
        while (Symbol(keyword, '['))
            keyword = Skip(_matches[keyword] + 1);
        while (IsModifier(keyword))
        {
            if (InlineAccess(keyword))
                return;
            keyword = Skip(keyword + 1);
        }
        if (Is(keyword, "union"))
        {
            auto* structure = dynamic_cast<StructDeclaration*>(&container);
            const size_t body = Skip(keyword + 1);
            if (!structure || fieldKind != VariableDeclaration::Kind::Field || unionGroup || !Symbol(body, '{'))
            {
                Report("Use an anonymous union { fields } block inside a struct.", keyword);
                return;
            }
            const size_t close = _matches[body], before = container.Fields.Count(), group = before + 1;
            structure->IsUnion = true;
            ReadMembers(container, placements, body + 1, close, fieldKind, inherited, group);
            if (container.Fields.Count() == before)
                Report("An anonymous union requires at least one field.", keyword);
            for (size_t n = before; n < container.Fields.Count(); ++n)
                if (container.GetField(n)->Accessibility == VariableDeclaration::Access::Default)
                    container.GetField(n)->Accessibility = access;
            cursor = Skip(close + 1);
            if (Symbol(cursor, ';'))
                ++cursor;
            continue;
        }
        IContainer::ContainerKind childKind;
        if (fieldKind != VariableDeclaration::Kind::EnumValue && fieldKind != VariableDeclaration::Kind::Local &&
            DeclarationKind(keyword, childKind))
        {
            size_t next = 0;
            if (!FindDeclaration(start, keyword, next, childKind))
                return;
            if (next > end)
            {
                Report("Child declaration extends outside its container.", keyword);
                return;
            }
            if (container.GetKind() == IContainer::ContainerKind::Struct &&
                childKind != IContainer::ContainerKind::Node && childKind != IContainer::ContainerKind::Assembly &&
                childKind != IContainer::ContainerKind::Event)
            {
                Report("Structs accept fields, nonvirtual node/asm functions and function-pointer events; nested containers and macros are not supported here.", keyword);
                cursor = next;
                continue;
            }
            if (container.GetKind() == IContainer::ContainerKind::Library &&
                childKind != IContainer::ContainerKind::Node && childKind != IContainer::ContainerKind::Assembly &&
                childKind != IContainer::ContainerKind::Macro && childKind != IContainer::ContainerKind::Event)
            {
                Report("Libraries contain fields and functions only; nested containers are not supported here.",
                       keyword);
                cursor = next;
                continue;
            }
            if (container.GetKind() == IContainer::ContainerKind::Interface)
            {
                if (childKind != IContainer::ContainerKind::Event)
                {
                    Report(
                        "Interfaces accept event/function-pointer signatures and properties only; use 'event', not node/asm/macro or a nested container.",
                        keyword);
                    cursor = next;
                    continue;
                }
                size_t terminator = Skip(keyword + 1);
                while (terminator < next && !Symbol(terminator, '{') && !Symbol(terminator, ';'))
                {
                    if (Symbol(terminator, '(') || Symbol(terminator, '['))
                        terminator = _matches[terminator] + 1;
                    else
                        ++terminator;
                }
                if (!Symbol(terminator, ';'))
                {
                    Report("Interface events cannot have implementation bodies; end the signature with ';'.",
                           terminator);
                    cursor = next;
                    continue;
                }
            }
            auto child = NewContainer(childKind);
            child->SetLines(Slice(ByteAt(start), ByteAt(next)));
            auto* declaration = static_cast<IContainer*>(child.Get());
            declaration->Parshe();
            if (!declaration->HasExplicitAccessibility)
                declaration->Accessibility = access;
            if (container.GetKind() == IContainer::ContainerKind::Struct)
                if (auto* node = dynamic_cast<NodeDeclaration*>(declaration))
                {
                    bool receiver = false, usesThis = false;
                    for (size_t p = 0; p < node->Pins.Count(); ++p)
                        receiver = receiver || node->GetPin(p)->Name.Equals(VEUtils::String("this"));
                    TypeInfo builtin;
                    if (TypeInfo::TryBuiltin(container.Name.CStr(),builtin))
                        for (size_t p = 0; p < node->Pins.Count(); ++p)
                            if (auto* pin = node->GetPin(p))
                                if (pin->Name.Equals(VEUtils::String("this")))
                                {
                                    if (p || pin->DeclaredType.Type != builtin.Type || pin->DeclaredType.IsArray() ||
                                        pin->Flow != VariableDeclaration::Direction::In)
                                        Report("The built-in receiver must be the first input and use its own type.",keyword);
                                    pin->IsReference = true;
                                }
                    for (const auto& token : Tokenizer::Tokenize(node->Generate()))
                        usesThis = usesThis || token.text.Equals(VEUtils::String("this"));
                    if (!receiver && usesThis)
                    {
                        auto pin = Anchor(new VariableDeclaration());
                        auto* value = static_cast<VariableDeclaration*>(pin.Get());
                        value->Type = VariableDeclaration::Kind::Parameter;
                        value->Name.Assign("this");
                        value->DeclaredType = TypeInfo::FromName(container.Name.CStr());
                        value->Flow = VariableDeclaration::Direction::In;
                        value->IsReference = true;
                        value->IsConst = node->IsPure;
                        decltype(node->Fields) fields; fields.Add(pin);
                        for (const auto& field : node->Fields) fields.Add(field);
                        node->Fields = static_cast<decltype(fields)&&>(fields);
                        node->RefreshPins();
                    }
                }
            _errors = _errors || declaration->HasErrors();
            container.Declarations.Add(child);
            container.Members.Add(child);
            placements.Add({ByteAt(start), ByteAt(next), static_cast<Anchor&&>(child)});
            cursor = next;
            continue;
        }
        if (fieldKind == VariableDeclaration::Kind::Field)
        {
            size_t next = 0;
            if (ReadProperty(container, placements, start, keyword, end, access, next))
            {
                if (unionGroup)
                    Report("Union blocks contain fields only; implemented properties belong on graphs or blueprints.",
                           keyword);
                cursor = next;
                continue;
            }
        }
        size_t finish = significant;
        const char separator = fieldKind == VariableDeclaration::Kind::EnumValue ? ',' : ';';
        while (finish < end && !Symbol(finish, separator))
        {
            if (Symbol(finish, '(') || Symbol(finish, '[') || Symbol(finish, '{'))
                finish = _matches[finish] + 1;
            else
                ++finish;
        }
        if (fieldKind != VariableDeclaration::Kind::EnumValue && finish == end)
        {
            if (container.GetKind() == IContainer::ContainerKind::Interface)
                Report("Expected an event or property signature in interface.", significant);
            else
                Report("Expected a field declaration ending in ';'.", significant);
            return;
        }
        const size_t next = finish < end ? finish + 1 : finish;
        if (container.GetKind() != IContainer::ContainerKind::Interface)
        {
            const size_t before = container.Fields.Count();
            AddField(container, placements, start, finish, next, fieldKind, access, inherited);
            for (size_t n = before; n < container.Fields.Count(); ++n)
            {
                auto* field = container.GetField(n);
                field->UnionGroup = unionGroup;
                if (unionGroup && (field->HasDefault || field->IsReference || field->IsConst))
                    Report("Union fields cannot have defaults, const or reference storage.", significant);
            }
            if (fieldKind == VariableDeclaration::Kind::EnumValue && container.Fields.Count() == before)
                Report("Invalid enum value declaration.", start);
            else if (container.Fields.Count() == before)
                Report("Invalid field declaration.", start);
        }
        else
            Report("Interfaces cannot contain stored variables; declare a property or event signature instead.",
                   significant);
        cursor = next;
    }
}

auto Source::Parser::ReadFields(IContainer& container) -> void
{
    container.Fields.Clear();
    container.Declarations.Clear();
    container.Properties.Clear();
    container.Members.Clear();
    size_t keyword = 0, afterDeclaration = 0;
    IContainer::ContainerKind kind;
    if (!FindDeclaration(0, keyword, afterDeclaration, kind))
        return;
    const size_t name = Skip(keyword + 1);
    size_t cursor = Skip(name + 1);
    container.TemplateParameters.Clear();
    if (Symbol(cursor, '<'))
    {
        const size_t finish = AngleEnd(cursor);
        if (finish == None)
        {
            Report("Unclosed template parameter list.", cursor);
            return;
        }
        cursor = Skip(cursor + 1);
        while (cursor < finish - 1)
        {
            IContainer::TemplateParameter parameter;
            if (Is(cursor, "const"))
            {
                parameter.IsType = false;
                parameter.IsConst = true;
                cursor = Skip(cursor + 1);
            }
            if (cursor >= finish || _tokens[cursor].kind != Token::Identifier)
            {
                Report("Expected template parameter type.", cursor);
                return;
            }
            const size_t parameterStart = cursor, look = Skip(cursor + 1);
            const bool ellipsis =
                Symbol(look, '.') && Symbol(Skip(look + 1), '.') && Symbol(Skip(Skip(look + 1) + 1), '.');
            const size_t packName = ellipsis ? Skip(Skip(Skip(look + 1) + 1) + 1) : None;
            const bool explicitPack = packName < _tokens.Count() && _tokens[packName].kind == Token::Identifier;
            const bool shorthand = kind == IContainer::ContainerKind::Blueprint && !explicitPack &&
                                   (Symbol(look, ',') || Symbol(look, '>') || ellipsis);
            if (shorthand)
            {
                parameter.Type = TypeInfo::FromName("Wildcard");
                parameter.Name = _tokens[cursor].text;
                cursor = look;
                if (Symbol(cursor, '.'))
                {
                    for (int n = 0; n < 3; ++n)
                    {
                        if (!Symbol(cursor, '.'))
                        {
                            Report("Expected '...' after blueprint pack name.", cursor);
                            return;
                        }
                        cursor = Skip(cursor + 1);
                    }
                    parameter.IsPack = true;
                }
                for (const auto& old : container.TemplateParameters)
                    if (old.Name.Equals(parameter.Name))
                    {
                        Report("Duplicate template parameter name.", parameterStart);
                        return;
                    }
                container.TemplateParameters.Add(static_cast<IContainer::TemplateParameter&&>(parameter));
                if (parameter.IsPack && !Symbol(cursor, '>'))
                {
                    Report("A blueprint type pack must be final.", cursor);
                    return;
                }
                if (Symbol(cursor, '>'))
                    break;
                if (!Symbol(cursor, ','))
                {
                    Report("Expected ',' or '>' after blueprint parameter.", cursor);
                    return;
                }
                cursor = Skip(cursor + 1);
                continue;
            }
            const size_t restrictionStart = cursor;
            cursor = Skip(cursor + 1);
            while (Symbol(cursor, '.') && !Symbol(Skip(cursor + 1), '.'))
            {
                cursor = Skip(cursor + 1);
                if (cursor >= finish || _tokens[cursor].kind != Token::Identifier)
                {
                    Report("Expected a qualified template restriction.", cursor);
                    return;
                }
                cursor = Skip(cursor + 1);
            }
            if (Symbol(cursor, '<'))
            {
                const size_t end = AngleEnd(cursor);
                if (end == None)
                {
                    Report("Unclosed template restriction.", cursor);
                    return;
                }
                cursor = Skip(end);
            }
            while (Symbol(cursor, '['))
            {
                if (_matches[cursor] == None)
                {
                    Report("Unclosed template array restriction.", cursor);
                    return;
                }
                cursor = Skip(_matches[cursor] + 1);
            }
            VEUtils::Array<Token> restrictionTokens;
            for (size_t n = restrictionStart; n < cursor; ++n)
                restrictionTokens.Add(_tokens[n]);
            VEUtils::String restrictionError;
            if (!TypeFormatParser::Parse(restrictionTokens, parameter.Type, restrictionError, true))
            {
                Report("Invalid template restriction.", restrictionStart);
                return;
            }
            if (parameter.Type.IsArray())
                parameter.IsType = true;
            if (!parameter.IsType && !parameter.Type.IsInteger())
            {
                Report("Value template parameters require an integer type.", restrictionStart);
                return;
            }
            if (Symbol(cursor, '.') && Symbol(Skip(cursor + 1), '.') && Symbol(Skip(Skip(cursor + 1) + 1), '.'))
            {
                if (kind != IContainer::ContainerKind::Blueprint || !parameter.IsType)
                {
                    Report("Type packs are supported only in blueprint parameters.", cursor);
                    return;
                }
                parameter.IsPack = true;
                cursor = Skip(Skip(Skip(cursor + 1) + 1) + 1);
            }
            if (cursor >= finish || _tokens[cursor].kind != Token::Identifier)
            {
                Report("Expected template parameter name.", cursor);
                return;
            }
            parameter.Name = _tokens[cursor].text;
            for (const auto& old : container.TemplateParameters)
                if (old.Name.Equals(parameter.Name))
                {
                    Report("Duplicate template parameter name.", cursor);
                    return;
                }
            container.TemplateParameters.Add(static_cast<IContainer::TemplateParameter&&>(parameter));
            cursor = Skip(cursor + 1);
            if (parameter.IsPack && !Symbol(cursor, '>'))
            {
                Report("A blueprint type pack must be the final parameter.", cursor);
                return;
            }
            if (Symbol(cursor, '>'))
                break;
            if (!Symbol(cursor, ','))
            {
                Report("Expected ',' or '>' after template parameter.", cursor);
                return;
            }
            cursor = Skip(cursor + 1);
        }
        cursor = Skip(finish);
    }
    VEUtils::Array<Placement> placements;
    using K = IContainer::ContainerKind;
    const bool function = kind == K::Node || kind == K::Macro || kind == K::Assembly || kind == K::Event;
    if (function)
    {
        ReadParameters(container, placements, cursor);
        cursor = Skip(_matches[cursor] + 1);
    }
    const size_t headerType = cursor;
    if (!function && Symbol(cursor, ':') && Is(Skip(cursor + 1), "const"))
    {
        TypeInfo extension;
        VEUtils::String error;
        size_t after = cursor;
        if (!TypeFormatParser::Prefix(_tokens, Skip(cursor + 1), extension, after, error))
        {
            Report(error.CStr(), cursor);
            return;
        }
        container.CompilerLiteralExtension = extension;
        cursor = after;
    }
    while (cursor < _tokens.Count() && !Symbol(cursor, '{') && !Symbol(cursor, ';'))
    {
        if (function && Is(cursor, "pure"))
            static_cast<NodeDeclaration&>(container).IsPure = true;
        if (Symbol(cursor, '(') || Symbol(cursor, '['))
            cursor = _matches[cursor] + 1;
        else
            ++cursor;
    }
    if (Symbol(cursor, '{'))
    {
        const size_t close = _matches[cursor];
        if (kind == K::Enum)
        {
            VEUtils::Array<Token> underlying;
            if (Symbol(headerType, ':'))
                CopyTokens(Skip(headerType + 1), TrimEnd(headerType + 1, cursor), underlying);
            if (underlying.IsEmpty())
            {
                if (Symbol(headerType, ':'))
                    Report("Expected a core value type after enum ':'.", headerType);
                Token type;
                type.kind = Token::Identifier;
                type.text.Assign("int");
                type.line = 0;
                type.col = 0;
                underlying.Add(static_cast<Token&&>(type));
            }
            VariableDeclaration descriptor;
            descriptor.TypeTokens = underlying;
            DescribeFieldType(descriptor);
            static_cast<EnumDeclaration&>(container).UnderlyingType = descriptor.DeclaredType;
            if (!descriptor.DeclaredType.IsCoreValue())
                Report(
                    "Enum underlying type must be a fixed-size core scalar value type; arrays, Wildcard and user-defined types are not supported.",
                    headerType);
            ReadMembers(container, placements, cursor + 1, close, VariableDeclaration::Kind::EnumValue, &underlying);
        }
        else if (!function)
            ReadMembers(container, placements, cursor + 1, close, VariableDeclaration::Kind::Field);
        else
        {
            if (kind == K::Node || kind == K::Macro)
                ValidateHighLevelBody(cursor + 1, close);
            ValidateLocalScopes(cursor + 1, close);
            // Only explicit local blocks contain local declarations; node calls remain body source.
            size_t member = cursor + 1;
            while (member < close)
            {
                member = Skip(member);
                size_t declarationKeyword = member;
                while (Symbol(declarationKeyword, '['))
                    declarationKeyword = Skip(_matches[declarationKeyword] + 1);
                if (kind == K::Macro && Is(declarationKeyword, "blueprint"))
                {
                    size_t next = 0;
                    K nestedKind = K::Blueprint;
                    if (!FindDeclaration(member, declarationKeyword, next, nestedKind) || next > close)
                        return;
                    auto child = NewContainer(K::Blueprint);
                    child->SetLines(Slice(ByteAt(member), ByteAt(next)));
                    auto* declaration = static_cast<IContainer*>(child.Get());
                    declaration->Parshe();
                    if (container.GetKind() == IContainer::ContainerKind::Struct)
                if (auto* node = dynamic_cast<NodeDeclaration*>(declaration))
                {
                    bool receiver = false, usesThis = false;
                    for (size_t p = 0; p < node->Pins.Count(); ++p)
                        receiver = receiver || node->GetPin(p)->Name.Equals(VEUtils::String("this"));
                    TypeInfo builtin;
                    if (TypeInfo::TryBuiltin(container.Name.CStr(),builtin))
                        for (size_t p = 0; p < node->Pins.Count(); ++p)
                            if (auto* pin = node->GetPin(p))
                                if (pin->Name.Equals(VEUtils::String("this")))
                                {
                                    if (p || pin->DeclaredType.Type != builtin.Type || pin->DeclaredType.IsArray() ||
                                        pin->Flow != VariableDeclaration::Direction::In)
                                        Report("The built-in receiver must be the first input and use its own type.",keyword);
                                    pin->IsReference = true;
                                }
                    for (const auto& token : Tokenizer::Tokenize(node->Generate()))
                        usesThis = usesThis || token.text.Equals(VEUtils::String("this"));
                    if (!receiver && usesThis)
                    {
                        auto pin = Anchor(new VariableDeclaration());
                        auto* value = static_cast<VariableDeclaration*>(pin.Get());
                        value->Type = VariableDeclaration::Kind::Parameter;
                        value->Name.Assign("this");
                        value->DeclaredType = TypeInfo::FromName(container.Name.CStr());
                        value->Flow = VariableDeclaration::Direction::In;
                        value->IsReference = true;
                        value->IsConst = node->IsPure;
                        decltype(node->Fields) fields; fields.Add(pin);
                        for (const auto& field : node->Fields) fields.Add(field);
                        node->Fields = static_cast<decltype(fields)&&>(fields);
                        decltype(node->Pins) pins; pins.Add(pin);
                        for (const auto& field : node->Pins) pins.Add(field);
                        node->Pins = static_cast<decltype(pins)&&>(pins);
                    }
                }
            _errors = _errors || declaration->HasErrors();
                    container.Declarations.Add(child);
                    container.Members.Add(child);
                    placements.Add({ByteAt(member), ByteAt(next), child});
                    member = next;
                    continue;
                }
                if (Is(member, "local") && Symbol(Skip(member + 1), '{'))
                {
                    const size_t open = Skip(member + 1), end = _matches[open];
                    ReadMembers(container, placements, open + 1, end, VariableDeclaration::Kind::Local);
                    member = end + 1;
                }
                else if (member < close)
                {
                    if (!_tokens[member].IsTrivia() && !Symbol(member, ';'))
                        static_cast<NodeDeclaration&>(container).HasUnboundBody = true;
                    if (Symbol(member, '(') || Symbol(member, '[') || Symbol(member, '{'))
                        member = _matches[member] + 1;
                    else
                        ++member;
                }
            }
        }
    }
    // Replace only recognized source chunks with references; all separators/trivia outside them stay byte-identical.
    ApplyPlacements(container, placements, 0, _length);
}

auto Source::Parser::ParseHeader(IContainer& container) -> bool
{
    if (auto* tag = dynamic_cast<TagDeclaration*>(&container))
        return ReadTag(*tag);
    container.Name.Clear();
    container.Attributes.Clear();
    container.DocumentationComments.Clear();
    if (auto* node = dynamic_cast<NodeDeclaration*>(&container))
    {
        node->IsPure = node->Accessor == NodeDeclaration::AccessorKind::Get;
        node->HasUnboundBody = false;
    }
    container.Accessibility = VariableDeclaration::Access::Default;
    container.HasExplicitAccessibility = false;
    if (_errors)
        return false;
    size_t cursor = 0;
    bool seenAttributes = false;
    while (cursor < _tokens.Count())
    {
        if (_tokens[cursor].IsTrivia())
        {
            if (IsDoc(cursor))
            {
                if (seenAttributes)
                    Report("Documentation comments must precede the declaration's attributes.", cursor, true);
                else
                    container.DocumentationComments.Add(_tokens[cursor]);
            }
            ++cursor;
            continue;
        }
        if (!Symbol(cursor, '['))
            break;
        seenAttributes = true;
        AttributeSection section;
        if (!ReadSection(cursor, section))
            return false;
        if (section.Target == AttributeTarget::Assembly || section.Target == AttributeTarget::Module)
            Report("Assembly/module attributes belong at file scope before declarations.", cursor);
        else
            container.Attributes.Add(static_cast<AttributeSection&&>(section));
        cursor = _matches[cursor] + 1;
    }
    while (IsModifier(cursor))
    {
        if (AccessAt(cursor, container.Accessibility))
        {
            const auto* accessor = dynamic_cast<const NodeDeclaration*>(&container);
            if (!accessor || accessor->Accessor == NodeDeclaration::AccessorKind::None)
            {
                InlineAccess(cursor);
                return false;
            }
            container.HasExplicitAccessibility = true;
        }
        cursor = Skip(cursor + 1);
    }
    if (auto* node = dynamic_cast<NodeDeclaration*>(&container))
    {
        if (node->Accessor != NodeDeclaration::AccessorKind::None)
        {
            const char* name = node->Accessor == NodeDeclaration::AccessorKind::Get ? "get" : "set";
            if (!Is(cursor, name) || !node->AccessorValue)
            {
                Report("Invalid property accessor declaration.", cursor);
                return false;
            }
            node->Name.Assign(name);
            const size_t body = Skip(cursor + 1);
            if (!Symbol(body, '{') && !Symbol(body, ';'))
            {
                Report("Expected an accessor body or ';'.", body);
                return false;
            }
            const bool bodyless = Symbol(body, ';');
            // Only interface accessors are signatures. Implemented properties
            // must contain real code, including accessors emitted by bindings.
            node->IsAutomaticAccessor = false;
            if (bodyless && node->Type != NodeDeclaration::Event)
            {
                Report(node->Accessor == NodeDeclaration::AccessorKind::Get
                           ? "Property getter requires an implementation body; 'get;' is allowed only in interfaces."
                           : "Property setter requires an implementation body; 'set;' is allowed only in interfaces.", body);
                return false;
            }
            if (!bodyless && node->Accessor == NodeDeclaration::AccessorKind::Get)
            {
                size_t statement = Skip(body + 1);
                while (Symbol(statement, ';')) statement = Skip(statement + 1);
                if (statement == _matches[body])
                {
                    Report("Property getter body is empty; provide code that produces 'value'.", body);
                    return false;
                }
            }
            node->Fields.Clear();
            node->Declarations.Clear();
            node->Properties.Clear();
            node->Members.Clear();
            node->Fields.Add(node->AccessorValue);
            VEUtils::Array<Placement> placements;
            const size_t finish = bodyless ? body + 1 : _matches[body] + 1;
            if (!bodyless)
            {
                const size_t close = _matches[body];
                ValidateHighLevelBody(body + 1, close);
                ValidateLocalScopes(body + 1, close);
                size_t member = body + 1;
                while (member < close)
                {
                    member = Skip(member);
                    if (Is(member, "local") && Symbol(Skip(member + 1), '{'))
                    {
                        const size_t open = Skip(member + 1), end = _matches[open];
                        ReadMembers(*node, placements, open + 1, end, VariableDeclaration::Kind::Local);
                        member = end + 1;
                    }
                    else if (member < close)
                    {
                        if (!_tokens[member].IsTrivia() && !Symbol(member, ';'))
                            node->HasUnboundBody = true;
                        if (Symbol(member, '(') || Symbol(member, '[') || Symbol(member, '{'))
                            member = _matches[member] + 1;
                        else
                            ++member;
                    }
                }
            }
            const size_t tail = Skip(finish);
            if (tail < _tokens.Count() && _tokens[tail].kind != Token::EndOfFile)
                Report("Unexpected text after property accessor.", tail);
            ApplyPlacements(*node, placements, 0, _length);
            return !_errors;
        }
    }
    IContainer::ContainerKind kind;
    if (!DeclarationKind(cursor, kind) || kind != container.GetKind())
    {
        Report("Source declaration does not match its container type.", cursor);
        return false;
    }
    if (auto* structure = dynamic_cast<StructDeclaration*>(&container))
        structure->IsUnion = false;
    cursor = Skip(cursor + 1);
    if (cursor >= _tokens.Count() || _tokens[cursor].kind != Token::Identifier)
    {
        Report("Expected a declaration name.", cursor);
        return false;
    }
    container.Name = _tokens[cursor].text;
    if (auto* structure = dynamic_cast<StructDeclaration*>(&container))
    {
        structure->HasLiteralBase = false;
        structure->LiteralBase = TypeInfo{};
        structure->BaseTypes.Clear();
        TypeInfo builtin;
        if (TypeInfo::TryBuiltin(container.Name.CStr(), builtin) &&
            (builtin.IsCoreValue() || builtin.Type == TypeInfo::Kind::Boolean || builtin.Type == TypeInfo::Kind::Pointer))
        {
            structure->HasLiteralBase = true;
            structure->LiteralBase = builtin;
            structure->LiteralBase.IsLiteralType = true;
        }
        size_t base = Skip(cursor + 1);
        if (structure->IsUnion && Symbol(base, ':'))
        {
            Report("Unions cannot have extensions.", base);
            return false;
        }
        if (Symbol(base, ':') && Is(Skip(base + 1), "const"))
        {
            base = Skip(base + 1);
            if (Is(base, "const"))
                base = Skip(base + 1);
            TypeInfo literal;
            if (base >= _tokens.Count() || !TypeInfo::TryBuiltin(_tokens[base].text.CStr(), literal) ||
                (!literal.IsCoreValue() && literal.Type != TypeInfo::Kind::Boolean))
                Report("Expected a compiler scalar literal after struct ': const'.", base);
            else if (!Symbol(Skip(base + 1), '{'))
                Report("A literal-backed struct has exactly one scalar base and no array shape.", Skip(base + 1));
            else
            {
                structure->HasLiteralBase = true;
                structure->LiteralBase = literal;
            }
        }
        else if (Symbol(base, ':'))
        {
            base = Skip(base + 1);
            while (base < _tokens.Count() && !Symbol(base, '{'))
            {
                VEUtils::String name;
                if (_tokens[base].kind != Token::Identifier)
                {
                    Report("Expected a struct extension type.", base);
                    break;
                }
                name = _tokens[base].text;
                base = Skip(base + 1);
                while (Symbol(base, '.'))
                {
                    base = Skip(base + 1);
                    if (_tokens[base].kind != Token::Identifier)
                    {
                        Report("Expected a qualified struct extension type.", base);
                        break;
                    }
                    name.Append(".");
                    name.Append(_tokens[base].text.CStr());
                    base = Skip(base + 1);
                }
                structure->BaseTypes.Add(TypeInfo::FromName(name.CStr()));
                if (Symbol(base, ','))
                {
                    base = Skip(base + 1);
                    continue;
                }
                if (!Symbol(base, '{'))
                    Report("Expected ',' or '{' after struct extension type.", base);
                break;
            }
            if (!structure->BaseTypes.Count())
                Report("Struct extension requires a base type.", base);
        }
    }
    if (kind == IContainer::ContainerKind::Library)
    {
        auto& library = static_cast<LibraryDeclaration&>(container);
        library.IsGlobal = false;
        size_t marker = Skip(cursor + 1);
        if (Symbol(marker, ':'))
        {
            marker = Skip(marker + 1);
            if (!Is(marker, "global"))
                Report("Expected 'global' after library ':'.", marker);
            else
                library.IsGlobal = true;
        }
    }
    if (!_errors)
        ReadFields(container);

    container.TypeAliasTarget = TypeInfo();
    if (kind == IContainer::ContainerKind::Blueprint && !container.TemplateParameters.Count() &&
        !container.Fields.Count() && !container.Declarations.Count() && !container.Properties.Count())
    {
        size_t base = Skip(cursor + 1);
        if (Symbol(base, ':'))
        {
            TypeInfo target; VEUtils::String failure; size_t finish = 0;
            if (TypeFormatParser::Prefix(_tokens, Skip(base + 1), target, finish, failure) && Symbol(Skip(finish), '{'))
                container.TypeAliasTarget = target;
        }
    }

    if (const auto* structure = dynamic_cast<const StructDeclaration*>(&container))
        if (structure->HasLiteralBase && structure->Fields.Count())
            Report("Scalar-backed structs own fixed built-in storage; additional instance fields are not allowed.",
                   cursor);
    if (const auto* structure = dynamic_cast<const StructDeclaration*>(&container))
        if (structure->IsUnion && structure->BaseTypes.Count())
            Report("Structs with union storage cannot have extensions yet.", cursor);
    if (auto* node = dynamic_cast<NodeDeclaration*>(&container))
        if ((node->Type == NodeDeclaration::Assembly || node->Type == NodeDeclaration::Macro) &&
            !node->HasValidExecutionPins())
        {
            if (node->Type == NodeDeclaration::Macro && !node->GetExecPinCount(VariableDeclaration::Direction::In) &&
                !node->GetExecPinCount(VariableDeclaration::Direction::Out))
                Report(
                    "Non-pure macros require explicit input and output exec pins; macros never receive implicit exec/then pins.",
                    cursor);
            else
                Report(
                    "ASM/macro declarations with explicit exec pins require at least one 'in exec' and one 'out exec'; default execute/then pins are not added to an explicit signature.",
                    cursor);
        }
    return !_errors;
}

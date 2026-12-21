#include "Internal/SourceParser.h"
#include "TypeFormatParser.h"
#include "../Runtime/CompositeInitializer.h"

auto Source::Parser::ReadValue(size_t first, size_t end) -> VEUtils::SharedObject<VariableDeclaration::Value>
{
    using Value = VariableDeclaration::Value;
    end = TrimEnd(first, end);
    auto value = VEUtils::SharedObject<Value>(new Value());
    CopyTokens(first, end, value->Tokens);
    size_t cursor = Skip(first);
    // A bracket ending at the value boundary is the array literal itself. Otherwise it
    // can prefix another value with attributes: [Row] [[Cell] a, [Cell] b].
    while (cursor < end && Symbol(cursor, '[') && _matches[cursor] + 1 < end)
    {
        const size_t after = Skip(_matches[cursor] + 1);
        if (after >= end || (Symbol(after, '.') || Symbol(after, ',')))
            break;
        const size_t name = Skip(cursor + 1);
        if (name >= _matches[cursor] || _tokens[name].kind != Token::Identifier)
            break;
        AttributeSection section;
        if (!ReadSection(cursor, section))
            return VEUtils::SharedObject<Value>();
        value->Attributes.Add(static_cast<AttributeSection&&>(section));
        cursor = after;
    }
    if (cursor >= end)
    {
        Report("Expected a value after its attributes.", first);
        return VEUtils::SharedObject<Value>();
    }
    if ((Symbol(cursor, '[') || Symbol(cursor, '{')) && _matches[cursor] == end - 1)
    {
        value->IsArray = Symbol(cursor, '[');
        value->IsGroup = Symbol(cursor, '{');
        size_t element = cursor + 1;
        while (Skip(element) < end - 1)
        {
            size_t finish = element;
            while (finish < end - 1 && !Symbol(finish, ','))
            {
                if (Symbol(finish, '[') || Symbol(finish, '(') || Symbol(finish, '{'))
                    finish = _matches[finish] + 1;
                else
                    ++finish;
            }
            if (Skip(element) == finish)
            {
                Report("Missing array element.", finish);
                return VEUtils::SharedObject<Value>();
            }
            auto child = ReadValue(element, finish);
            if (!child)
                return VEUtils::SharedObject<Value>();
            value->Elements.Add(static_cast<VEUtils::SharedObject<Value>&&>(child));
            element = finish < end - 1 ? finish + 1 : end - 1;
        }
    }
    return value;
}

auto Source::Parser::DescribeFieldType(VariableDeclaration& field) -> bool
{
    VEUtils::Array<Token> tokens = field.TypeTokens;
    for (const auto& token : field.ArrayShape)
        tokens.Add(token);
    TypeFormat::Text error;
    if (TypeFormatParser::Parse(tokens, field.DeclaredType, error))
    {
        if (field.DeclaredType.IsLiteralType && !field.DeclaredType.IsArray())
            field.IsConst = true;
        if (!field.Default)
            return true;
        if (field.DeclaredType.Type == TypeInfo::Kind::Bit)
        {
            if (CompositeInitializer::PackBits(field.DeclaredType, *field.Default, nullptr, error))
                return true;
        }
        else
        {
            // Resolve scalar expressions with the other declarations so independent failures accumulate.
            if (!field.DeclaredType.Format && !field.DeclaredType.IsArray() &&
                !field.Default->IsArray && !field.Default->IsGroup)
                return true;
            if (CompositeInitializer::Infer(field.DeclaredType, field.Default.Get(), error))
                return true;
        }
    }
    size_t location = 0;
    if (tokens.Count())
        for (size_t n = 0; n < _tokens.Count(); ++n)
            if (_tokens[n].line == tokens[0].line && _tokens[n].col == tokens[0].col)
            {
                location = n;
                break;
            }
    Report(error.CStr(), location);
    return false;
}

auto Source::Parser::ReadField(size_t first,
                               size_t end,
                               VariableDeclaration& field,
                               const VEUtils::Array<Token>* inherited,
                               bool requireFlow) -> bool
{
    end = TrimEnd(first, end);
    size_t cursor = ReadPrefix(first, end, field.Attributes, &field.DocumentationComments);
    if (cursor >= end)
        return false;
    if (InlineAccess(cursor))
        return false;
    if (field.Type == VariableDeclaration::Kind::EnumValue)
    {
        if (_tokens[cursor].kind != Token::Identifier)
        {
            Report("Expected an enum member name.", cursor);
            return false;
        }
        field.Name = _tokens[cursor].text;
        field.InheritedType = true;
        if (inherited)
            field.TypeTokens = *inherited;
        cursor = Skip(cursor + 1);
    }
    else
    {
        if (requireFlow && field.Type == VariableDeclaration::Kind::Parameter && !Is(cursor, "in") &&
            !Is(cursor, "out"))
        {
            Report("Node parameters must begin with 'in' or 'out'.", cursor);
            return false;
        }
        if (Is(cursor, "in") || Is(cursor, "out"))
        {
            field.Flow = Is(cursor, "in") ? VariableDeclaration::Direction::In : VariableDeclaration::Direction::Out;
            cursor = Skip(cursor + 1);
        }
        if (Is(cursor, "const"))
        {
            field.IsConst = true;
            cursor = Skip(cursor + 1);
        }
        if (cursor >= end || (_tokens[cursor].kind != Token::Identifier && !Symbol(cursor, '{')))
            return false;
        const size_t typeFirst = cursor;
        cursor = Symbol(cursor, '{') ? Skip(_matches[cursor] + 1) : Skip(cursor + 1);
        while (cursor < end && Symbol(cursor, '.'))
        {
            cursor = Skip(cursor + 1);
            if (cursor >= end || _tokens[cursor].kind != Token::Identifier)
                return false;
            cursor = Skip(cursor + 1);
        }
        if (Symbol(cursor, '<'))
        {
            const size_t angleEnd = AngleEnd(cursor);
            if (angleEnd == None)
            {
                Report("Unclosed template argument list.", cursor);
                return false;
            }
            cursor = Skip(angleEnd);
        }
        const size_t typeEnd = TrimEnd(typeFirst, cursor);
        CopyTokens(typeFirst, typeEnd, field.TypeTokens);
        size_t suffixFirst = typeEnd;
        while (cursor < end && (Symbol(cursor, '[') || Symbol(cursor, '{')))
        {
            const size_t next = _matches[cursor] + 1;
            CopyTokens(suffixFirst, next, field.ArrayShape);
            suffixFirst = next;
            cursor = Skip(next);
        }
        if (Is(cursor, "&"))
        {
            field.IsReference = true;
            cursor = Skip(cursor + 1);
        }
        if (cursor >= end || _tokens[cursor].kind != Token::Identifier)
            return false;
        field.Name = _tokens[cursor].text;
        cursor = Skip(cursor + 1);
    }
    if (cursor < end)
    {
        if (!Symbol(cursor, '='))
            return false;
        cursor = Skip(cursor + 1);
        if (Symbol(cursor, '>'))
            return false; // Property syntax belongs to a later parser.
        field.HasDefault = true;
        if (cursor >= end)
        {
            Report("Expected a field default value after '='.", cursor);
            return false;
        }
        field.Default = ReadValue(cursor, end);
        if (!field.Default)
            return false;
    }
    return DescribeFieldType(field);
}

auto Source::Parser::AddField(IContainer& container,
                              VEUtils::Array<Placement>& placements,
                              size_t first,
                              size_t end,
                              size_t sourceEnd,
                              VariableDeclaration::Kind kind,
                              VariableDeclaration::Access access,
                              const VEUtils::Array<Token>* inherited,
                              bool requireFlow) -> void
{
    auto anchor = MakeAnchor<VariableDeclaration>();
    auto* field = static_cast<VariableDeclaration*>(anchor.Get());
    field->Type = kind;
    field->Accessibility = access;
    field->Ordinal = container.Fields.Count();
    if (!ReadField(first, end, *field, inherited, requireFlow))
    {
        if (!_errors)
            Report("Expected a field declaration: type format, name, optional default value.", Skip(first));
        return;
    }
    const size_t begin = ByteAt(first), finish = ByteAt(sourceEnd);
    anchor->SetLines(Slice(begin, finish));
    container.Fields.Add(anchor);
    if (kind == VariableDeclaration::Kind::Field || kind == VariableDeclaration::Kind::EnumValue)
        container.Members.Add(anchor);
    placements.Add({begin, finish, static_cast<Anchor&&>(anchor)});
}

auto Source::Parser::ApplyPlacements(Source::IAnchor& container,
                                     const VEUtils::Array<Placement>& placements,
                                     size_t first,
                                     size_t last) -> void
{
    LineArray output;
    size_t consumed = first;
    for (const auto& placement : placements)
    {
        auto raw = Slice(consumed, placement.First);
        for (auto& line : raw)
            output.Add(static_cast<Line&&>(line));
        output.Add(Line::Placement(placement.Reference));
        consumed = placement.Last;
    }
    auto tail = Slice(consumed, last);
    for (auto& line : tail)
        output.Add(static_cast<Line&&>(line));
    container.SetLines(static_cast<LineArray&&>(output));
}

auto Source::Parser::ReadProperty(IContainer& container,
                                  VEUtils::Array<Placement>& placements,
                                  size_t first,
                                  size_t keyword,
                                  size_t end,
                                  VariableDeclaration::Access access,
                                  size_t& next) -> bool
{
    // A type may itself contain braces. Locate the property body only
    // after the complete type, optional reference and declaration name.
    size_t open = keyword;
    if (Is(open, "const"))
        open = Skip(open + 1);
    if (open >= end || _tokens[open].kind != Token::Identifier)
        return false;
    open = Skip(open + 1);
    while (Symbol(open, '.'))
    {
        open = Skip(open + 1);
        if (open >= end || _tokens[open].kind != Token::Identifier)
            return false;
        open = Skip(open + 1);
    }
    if (Symbol(open, '<'))
    {
        const size_t finish = AngleEnd(open);
        if (finish == None)
            return false;
        open = Skip(finish);
    }
    while (open < end && (Symbol(open, '[') || Symbol(open, '{')))
        open = Skip(_matches[open] + 1);
    if (Symbol(open, '&'))
        open = Skip(open + 1);
    if (open >= end || _tokens[open].kind != Token::Identifier)
        return false;
    open = Skip(open + 1);
    if (open >= end || !Symbol(open, '{'))
        return false;
    auto anchor = MakeAnchor<PropertyDeclaration>();
    auto* property = static_cast<PropertyDeclaration*>(anchor.Get());
    property->Accessibility = access;
    if (!ReadField(first, open, *property))
        return false;
    property->Ordinal = container.Members.Count();
    const size_t close = _matches[open];
    next = close + 1;
    if (Symbol(Skip(next), ';'))
        next = Skip(next) + 1;
    if (container.GetKind() == IContainer::ContainerKind::Library)
    {
        Report("Libraries contain fields and functions only; properties are not supported here.", keyword);
        return true;
    }
    VEUtils::Array<Placement> accessors;
    size_t cursor = open + 1;
    while (Skip(cursor) < close)
    {
        const size_t start = cursor;
        size_t name = Skip(cursor);
        while (Symbol(name, '['))
            name = Skip(_matches[name] + 1);
        while (IsModifier(name))
            name = Skip(name + 1);
        const bool get = Is(name, "get"), set = Is(name, "set");
        if (!get && !set)
        {
            Report("Expected a property 'get' or 'set' accessor.", name);
            break;
        }
        const size_t body = Skip(name + 1);
        if (!Symbol(body, '{') && !Symbol(body, ';'))
        {
            Report("Expected an accessor body or ';'.", body);
            break;
        }
        const size_t finish = Symbol(body, '{') ? _matches[body] + 1 : body + 1;
        if (finish > close)
        {
            Report("Accessor extends outside its property.", body);
            break;
        }
        if ((get && property->Getter) || (set && property->Setter))
        {
            Report("Duplicate property accessor.", name);
            break;
        }
        auto nodeAnchor = MakeAnchor<NodeDeclaration>();
        auto* node = static_cast<NodeDeclaration*>(nodeAnchor.Get());
        if (container.GetKind() == IContainer::ContainerKind::Interface)
        {
            node->Type = NodeDeclaration::Event;
            if (!Symbol(body, ';'))
                Report("Interface property accessors must be signatures ('get;' or 'set;'), not implementation bodies.",
                       body);
        }
        node->Accessor = get ? NodeDeclaration::AccessorKind::Get : NodeDeclaration::AccessorKind::Set;
        auto value = MakeAnchor<VariableDeclaration>();
        auto* parameter = static_cast<VariableDeclaration*>(value.Get());
        *parameter = static_cast<const VariableDeclaration&>(*property);
        parameter->Type = VariableDeclaration::Kind::Parameter;
        parameter->Name.Assign("value");
        parameter->Flow = get ? VariableDeclaration::Direction::Out : VariableDeclaration::Direction::In;
        parameter->Accessibility = VariableDeclaration::Access::Default;
        parameter->HasExplicitAccessibility = false;
        parameter->HasDefault = false;
        parameter->Ordinal = 0;
        parameter->Default.Reset();
        parameter->Attributes.Clear();
        parameter->DocumentationComments.Clear();
        parameter->GetLines().Clear();
        node->AccessorValue = value;
        node->SetLines(Slice(ByteAt(start), ByteAt(finish)));
        node->Parshe();
        bool usesReceiver = false;
        if (Symbol(body, '{'))
            for (size_t token = body + 1; token + 1 < finish; ++token)
                if (Is(token, "this")) usesReceiver = true;
        if (container.GetKind() == IContainer::ContainerKind::Struct && usesReceiver)
        {
            // Value-type accessors carry an explicit reference, just like ordinary
            // struct methods. Instance syntax supplies it; no graph handle is made.
            auto receiver = MakeAnchor<VariableDeclaration>();
            auto* pin = static_cast<VariableDeclaration*>(receiver.Get());
            pin->Type = VariableDeclaration::Kind::Parameter;
            pin->Name.Assign("this");
            pin->DeclaredType = TypeInfo::FromName(container.Name.CStr());
            pin->Flow = VariableDeclaration::Direction::In;
            pin->IsReference = true;
            pin->IsConst = get;
            node->Fields.Clear(); node->Fields.Add(receiver); node->Fields.Add(node->AccessorValue);
            node->RefreshPins();
        }
        if (!node->HasExplicitAccessibility)
            node->Accessibility = property->Accessibility;
        _errors = _errors || node->HasErrors();
        if (get)
            property->Getter = nodeAnchor;
        else
            property->Setter = nodeAnchor;
        accessors.Add({ByteAt(start), ByteAt(finish), nodeAnchor});
        cursor = finish;
    }
    if (!property->Getter && !property->Setter)
        Report("A property requires at least one accessor.", open);
    ApplyPlacements(*property, accessors, ByteAt(first), ByteAt(next));
    container.Properties.Add(anchor);
    container.Members.Add(anchor);
    placements.Add({ByteAt(first), ByteAt(next), anchor});
    return true;
}

auto Source::Parser::ReadParameters(IContainer& container,
                                    VEUtils::Array<Placement>& placements,
                                    size_t open,
                                    const ParameterRules* rules) -> void
{
    const size_t close = _matches[open];
    size_t first = open + 1;
    while (Skip(first) < close)
    {
        size_t end = first;
        while (end < close && !Symbol(end, ','))
        {
            if (Symbol(end, '<'))
            {
                const size_t finish = AngleEnd(end);
                if (finish == None)
                {
                    Report("Unclosed template argument list.", end);
                    return;
                }
                end = finish;
            }
            else if (Symbol(end, '(') || Symbol(end, '[') || Symbol(end, '{'))
                end = _matches[end] + 1;
            else
                ++end;
        }
        const size_t before = container.Fields.Count();
        AddField(container,
                 placements,
                 first,
                 end,
                 end < close ? end + 1 : end,
                 VariableDeclaration::Kind::Parameter,
                 VariableDeclaration::Access::Default,
                 nullptr,
                 rules ? rules->RequireFlow : true);
        if (container.Fields.Count() == before)
            Report("Invalid parameter declaration.", first);
        else if (rules)
        {
            const auto* field = container.GetField(before);
            if (!rules->AllowDefaults && field->HasDefault)
                Report("Defaults are not allowed in this parameter list.", first);
            if (!rules->AllowFlow && field->Flow != VariableDeclaration::Direction::None)
                Report("in/out is not allowed in this parameter list.", first);
            if (!rules->AllowReferences && field->IsReference)
                Report("References are not allowed in this parameter list.", first);
            if (!rules->AllowExec && field->DeclaredType.Name.Equals(VEUtils::String("exec")))
                Report("Exec is not allowed in this parameter list.", first);
        }
        first = end < close ? end + 1 : close;
    }
}

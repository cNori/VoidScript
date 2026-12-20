#include "Internal/SourceParser.h"
#include "TypeFormatParser.h"

auto Source::Parser::IsDoc(size_t index) const -> bool
{
    if (index >= _tokens.Count() || _tokens[index].kind != Token::Comment)
        return false;
    const auto& text = _tokens[index].text;
    return text.Length() >= 3 && text[0] == '/' &&
           ((text[1] == '/' && text[2] == '/' && (text.Length() == 3 || text[3] != '/')) ||
            (text[1] == '*' && text[2] == '*' && (text.Length() == 3 || text[3] != '*')));
}

auto Source::Parser::DeclarationKind(size_t index, IContainer::ContainerKind& kind) const -> bool
{
    using K = IContainer::ContainerKind;
    if (Is(index, "graph"))
        kind = K::Graph;
    else if (Is(index, "struct"))
        kind = K::Struct;
    else if (Is(index, "blueprint"))
        kind = K::Blueprint;
    else if (Is(index, "interface"))
        kind = K::Interface;
    else if (Is(index, "enum"))
        kind = K::Enum;
    else if (Is(index, "library"))
        kind = K::Library;
    else if (Is(index, "node"))
        kind = K::Node;
    else if (Is(index, "asm"))
        kind = K::Assembly;
    else if (Is(index, "macro"))
        kind = K::Macro;
    else if (Is(index, "event"))
        kind = K::Event;
    else
        return false;
    return true;
}

auto Source::Parser::IsModifier(size_t index) const -> bool
{
    return Is(index, "public") || Is(index, "private") || Is(index, "protected") || Is(index, "internal") ||
           Is(index, "static") || Is(index, "abstract") || Is(index, "sealed") || Is(index, "partial");
}

auto Source::Parser::AccessAt(size_t index, VariableDeclaration::Access& access) const -> bool
{
    using A = VariableDeclaration::Access;
    if (Is(index, "public"))
        access = A::Public;
    else if (Is(index, "private"))
        access = A::Private;
    else if (Is(index, "protected"))
        access = A::Protected;
    else if (Is(index, "internal"))
        access = A::Internal;
    else
        return false;
    return true;
}

auto Source::Parser::InlineAccess(size_t index) -> bool
{
    VariableDeclaration::Access access;
    if (!AccessAt(index, access))
        return false;
    Report(
        "Access modifiers are sections, not declaration prefixes. Use 'public:', 'private:', 'protected:' or 'internal:' inside a container; file-level declarations have no access prefix.",
        index);
    return true;
}

auto Source::Parser::FindDeclaration(size_t start, size_t& keyword, size_t& next, IContainer::ContainerKind& kind)
    -> bool
{
    keyword = Skip(start);
    while (Symbol(keyword, '['))
        keyword = Skip(_matches[keyword] + 1);
    while (IsModifier(keyword))
    {
        if (InlineAccess(keyword))
            return false;
        keyword = Skip(keyword + 1);
    }
    if (!DeclarationKind(keyword, kind))
    {
        Report("Expected a graph, struct, blueprint, interface, enum, library or node declaration.", keyword);
        return false;
    }
    const size_t name = Skip(keyword + 1);
    if (name >= _tokens.Count() || _tokens[name].kind != Token::Identifier)
    {
        Report("Expected a declaration name.", name);
        return false;
    }
    size_t cursor = Skip(name + 1);
    using K = IContainer::ContainerKind;
    const bool function = kind == K::Node || kind == K::Assembly || kind == K::Macro || kind == K::Event;
    if (!function && Symbol(cursor, '<'))
    {
        const size_t angleEnd = AngleEnd(cursor);
        if (angleEnd == None)
        {
            Report("Unclosed template parameter list.", cursor);
            return false;
        }
        cursor = Skip(angleEnd);
    }
    if (function)
    {
        if (!Symbol(cursor, '('))
        {
            Report("Expected a parameter list after the node name.", cursor);
            return false;
        }
        cursor = Skip(_matches[cursor] + 1);
    }
    if (!function && Symbol(cursor, ':') && Is(Skip(cursor + 1), "const"))
    {
        TypeInfo extension;
        VEUtils::String error;
        size_t after = cursor;
        if (!TypeFormatParser::Prefix(_tokens, Skip(cursor + 1), extension, after, error))
        {
            Report(error.CStr(), cursor);
            return false;
        }
        cursor = after;
    }
    while (cursor < _tokens.Count())
    {
        if (Symbol(cursor, '{'))
        {
            next = _matches[cursor] + 1;
            // Lowered C-like VASM may terminate a data container with };.
            // Keep the terminator in its source anchor for lossless writing.
            const size_t terminator = Skip(next);
            if (Symbol(terminator, ';'))
                next = terminator + 1;
            return true;
        }
        if (Symbol(cursor, ';'))
        {
            if (!function)
            {
                Report("Expected a container body before ';'.", cursor);
                return false;
            }
            next = cursor + 1;
            return true;
        }
        IContainer::ContainerKind following;
        if (DeclarationKind(cursor, following))
        {
            Report("Declaration is missing its body before the next declaration.", cursor);
            return false;
        }
        if (Symbol(cursor, '(') || Symbol(cursor, '['))
            cursor = _matches[cursor] + 1;
        else
            ++cursor;
        cursor = Skip(cursor);
    }
    Report("Expected a declaration body or terminating semicolon.", keyword);
    return false;
}

auto Source::Parser::ReadTag(TagDeclaration& tag) -> bool
{
    size_t cursor = Skip(0);
    if (!Symbol(cursor, '#') || !Is(Skip(cursor + 1), "tag"))
    {
        Report("Expected #tag declaration.", cursor);
        return false;
    }
    cursor = Skip(Skip(cursor + 1) + 1);
    if (!Symbol(cursor, '['))
    {
        Report("Expected allowed targets after #tag.", cursor);
        return false;
    }
    const size_t close = _matches[cursor];
    tag.AllowedTargets.Clear();
    cursor = Skip(cursor + 1);
    while (cursor < close)
    {
        if (_tokens[cursor].kind != Token::Identifier)
        {
            Report("Expected an attribute target name.", cursor);
            return false;
        }
        const auto target = _tokens[cursor].text;
        for (const auto& old : tag.AllowedTargets)
            if (old.Equals(target))
            {
                Report("Duplicate attribute target.", cursor);
                return false;
            }
        tag.AllowedTargets.Add(target);
        cursor = Skip(cursor + 1);
        if (cursor == close)
            break;
        if (!Symbol(cursor, ','))
        {
            Report("Expected ',' between attribute targets.", cursor);
            return false;
        }
        cursor = Skip(cursor + 1);
    }
    if (!tag.AllowedTargets.Count())
    {
        Report("A tag must allow at least one target.", cursor);
        return false;
    }
    cursor = Skip(close + 1);
    if (cursor >= _tokens.Count() || _tokens[cursor].kind != Token::Identifier)
    {
        Report("Expected an attribute name after allowed targets.", cursor);
        return false;
    }
    tag.Name = _tokens[cursor].text;
    cursor = Skip(cursor + 1);
    if (!Symbol(cursor, '('))
    {
        Report("Expected a tag parameter list.", cursor);
        return false;
    }
    tag.Fields.Clear();
    tag.Members.Clear();
    tag.Declarations.Clear();
    tag.Properties.Clear();
    ParameterRules rules;
    rules.RequireFlow = false;
    rules.AllowDefaults = false;
    rules.AllowFlow = false;
    rules.AllowReferences = false;
    rules.AllowExec = false;
    VEUtils::Array<Placement> placements;
    ReadParameters(tag, placements, cursor, &rules);
    for (size_t n = 0; n < tag.Fields.Count(); ++n)
        for (size_t earlier = 0; earlier < n; ++earlier)
            if (tag.GetField(earlier)->Name.Equals(tag.GetField(n)->Name))
                Report("Duplicate tag parameter name.", cursor);
    cursor = Skip(_matches[cursor] + 1);
    if (Symbol(cursor, ';'))
        cursor = Skip(cursor + 1);
    if (cursor < _tokens.Count() && _tokens[cursor].kind != Token::EndOfFile)
        Report("Tags have no body or execution modifiers.", cursor);
    ApplyPlacements(tag, placements, 0, _length);
    return !_errors;
}

auto Source::Parser::NewContainer(IContainer::ContainerKind kind) -> Anchor
{
    using K = IContainer::ContainerKind;
    switch (kind)
    {
    case K::Graph:
        return MakeAnchor<GraphDeclaration>();
    case K::Struct:
        return MakeAnchor<StructDeclaration>();
    case K::Blueprint:
        return MakeAnchor<BlueprintDeclaration>();
    case K::Interface:
        return MakeAnchor<GraphInterfaceDeclaration>();
    case K::Enum:
        return MakeAnchor<EnumDeclaration>();
    case K::Library:
        return MakeAnchor<LibraryDeclaration>();
    default:
        auto anchor = MakeAnchor<NodeDeclaration>();
        static_cast<NodeDeclaration*>(anchor.Get())->Type = kind == K::Assembly ? NodeDeclaration::Assembly
                                                            : kind == K::Macro  ? NodeDeclaration::Macro
                                                            : kind == K::Event  ? NodeDeclaration::Event
                                                                                : NodeDeclaration::Node;
        return anchor;
    }
}

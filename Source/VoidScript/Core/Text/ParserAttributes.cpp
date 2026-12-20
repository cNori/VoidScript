#include "Internal/SourceParser.h"

auto Source::Parser::Target(const VEUtils::String& text) -> AttributeTarget
{
    const char* name = text.CStr();
    if (!strcmp(name, "assembly"))
        return AttributeTarget::Assembly;
    if (!strcmp(name, "module"))
        return AttributeTarget::Module;
    if (!strcmp(name, "type"))
        return AttributeTarget::Type;
    if (!strcmp(name, "method"))
        return AttributeTarget::Method;
    if (!strcmp(name, "return"))
        return AttributeTarget::Return;
    if (!strcmp(name, "field"))
        return AttributeTarget::Field;
    if (!strcmp(name, "event"))
        return AttributeTarget::Event;
    if (!strcmp(name, "param"))
        return AttributeTarget::Param;
    if (!strcmp(name, "property"))
        return AttributeTarget::Property;
    if (!strcmp(name, "typevar"))
        return AttributeTarget::TypeVar;
    return AttributeTarget::Unknown;
}

auto Source::Parser::SectionTarget(size_t open) const -> AttributeTarget
{
    const size_t name = Skip(open + 1);
    return name < _tokens.Count() && Symbol(Skip(name + 1), ':') ? Target(_tokens[name].text)
                                                                 : AttributeTarget::Default;
}

auto Source::Parser::ReadSection(size_t open, AttributeSection& section) -> bool
{
    const size_t close = _matches[open];
    if (close == None)
        return false;
    for (size_t i = open; i <= close; ++i)
        section.Tokens.Add(_tokens[i]);
    size_t cursor = Skip(open + 1);
    if (cursor < close && Symbol(Skip(cursor + 1), ':'))
    {
        if (_tokens[cursor].kind != Token::Identifier)
        {
            Report("Expected an attribute target name before ':'.", cursor);
            return false;
        }
        section.Target = Target(_tokens[cursor].text);
        section.TargetName = _tokens[cursor].text;
        cursor = Skip(Skip(cursor + 1) + 1);
    }
    if (cursor >= close)
    {
        Report("Attribute lists must contain at least one attribute.", open);
        return false;
    }
    while (cursor < close)
    {
        Attribute attribute;
        if (_tokens[cursor].kind != Token::Identifier)
        {
            Report("Expected an attribute name.", cursor);
            return false;
        }
        attribute.Name = _tokens[cursor].text;
        cursor = Skip(cursor + 1);
        while (cursor < close && Symbol(cursor, '.'))
        {
            cursor = Skip(cursor + 1);
            if (cursor >= close || _tokens[cursor].kind != Token::Identifier)
            {
                Report("Expected a qualified attribute name after '.'.", cursor);
                return false;
            }
            attribute.Name.Append(".");
            attribute.Name.Append(_tokens[cursor].text.CStr());
            cursor = Skip(cursor + 1);
        }
        if (cursor < close && Symbol(cursor, '('))
        {
            attribute.HasArgumentList = true;
            const size_t end = _matches[cursor];
            if (end == None || end >= close)
                return false;
            for (size_t i = cursor + 1; i < end; ++i)
                attribute.Arguments.Add(_tokens[i]);
            cursor = Skip(end + 1);
        }
        section.Attributes.Add(static_cast<Attribute&&>(attribute));
        if (cursor == close)
            break;
        if (!Symbol(cursor, ','))
        {
            Report("Expected ',' or ']' after an attribute.", cursor);
            return false;
        }
        cursor = Skip(cursor + 1); // A single trailing comma is allowed, as in C#.
    }
    return true;
}

auto Source::Parser::ReadPrefix(size_t cursor,
                                size_t end,
                                VEUtils::Array<AttributeSection>& attributes,
                                VEUtils::Array<Token>* docs) -> size_t
{
    bool seenAttributes = false;
    while (cursor < end)
    {
        if (_tokens[cursor].IsTrivia())
        {
            if (docs && IsDoc(cursor))
            {
                if (seenAttributes)
                    Report("Documentation comments must precede attributes.", cursor, true);
                else
                    docs->Add(_tokens[cursor]);
            }
            ++cursor;
            continue;
        }
        if (!Symbol(cursor, '[') || _matches[cursor] >= end)
            break;
        AttributeSection section;
        if (!ReadSection(cursor, section))
            return end;
        // No host-specific target filtering: retain the exact target and every repeated attribute.
        attributes.Add(static_cast<AttributeSection&&>(section));
        seenAttributes = true;
        cursor = _matches[cursor] + 1;
    }
    return cursor;
}

auto Source::Parser::AttributeSectionOnly(AttributeSection& section) -> bool
{
    const size_t first = Skip(0);
    if (_errors || !Symbol(first, '[') || !ReadSection(first, section))
        return false;
    const size_t end = Skip(_matches[first] + 1);
    return end >= _tokens.Count() || _tokens[end].kind == Token::EndOfFile;
}

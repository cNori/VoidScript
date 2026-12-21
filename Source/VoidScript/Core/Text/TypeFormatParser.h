#pragma once
#include "../TypeInfo.h"

// Parses type formats only, never expressions, declarations or initializer values.
// Tokens and their original positions are retained for editor/source mapping.
class TypeFormatParser
{
    using Text = TypeFormat::Text;
    using Token = Tokenizer::Token;
    using Tokens = TypeFormat::Tokens;
    TypeFormat& _tree;
    size_t _at = 0;
    Text& _error;
    size_t Skip(size_t n) const
    {
        while (n < _tree.SourceTokens.Count() && _tree.SourceTokens[n].IsTrivia())
            ++n;
        return n;
    }
    bool Is(const char* s) const
    {
        return _at < _tree.SourceTokens.Count() && _tree.SourceTokens[_at].text.Equals(Text(s));
    }
    bool Identifier() const
    {
        return _at < _tree.SourceTokens.Count() && _tree.SourceTokens[_at].kind == Token::Identifier;
    }
    void Next()
    {
        _at = Skip(_at + 1);
    }
    bool Fail(const char* message)
    {
        if (_error.IsEmpty())
        {
            _error = Text(message);
            if (_at < _tree.SourceTokens.Count())
            {
                const auto& t = _tree.SourceTokens[_at];
                _error.Append(" (line ");
                _error.Append(TypeFormat::Index(size_t(t.line) + 1));
                _error.Append(", column ");
                _error.Append(TypeFormat::Index(size_t(t.col) + 1));
                _error.Append(")");
            }
        }
        return false;
    }
    bool Name(Text& name)
    {
        if (!Identifier())
            return Fail("Expected a type or member name.");
        name = _tree.SourceTokens[_at].text;
        Next();
        while (Is(".") && !(Skip(_at + 1) < _tree.SourceTokens.Count() &&
                            _tree.SourceTokens[Skip(_at + 1)].text.Equals(Text("."))))
        {
            Next();
            if (!Identifier())
                return Fail("Expected a name after '.'.");
            name.Append(".");
            name.Append(_tree.SourceTokens[_at].text);
            Next();
        }
        return true;
    }
    bool Attributes(VEUtils::Array<Source::AttributeSection>& sections)
    {
        while (Is("["))
        {
            Source::AttributeSection section;
            const size_t first = _at;
            Next();
            if (!Identifier())
                return Fail("Expected an attribute name.");
            const size_t after = Skip(_at + 1);
            if (after < _tree.SourceTokens.Count() && _tree.SourceTokens[after].text.Equals(Text(":")))
            {
                section.TargetName = _tree.SourceTokens[_at].text;
                section.Target = Source::AttributeTarget::Unknown;
                const char* names[] = {
                    "assembly", "module", "type", "method", "return", "field", "event", "param", "property", "typevar"};
                for (size_t n = 0; n < sizeof(names) / sizeof(names[0]); ++n)
                    if (section.TargetName.Equals(Text(names[n])))
                        section.Target = static_cast<Source::AttributeTarget>(n + 1);
                _at = after;
                Next();
            }
            while (!Is("]"))
            {
                Source::Attribute attribute;
                if (!Name(attribute.Name))
                    return false;
                if (Is("("))
                {
                    attribute.HasArgumentList = true;
                    Next();
                    size_t depth = 1;
                    while (_at < _tree.SourceTokens.Count() && depth)
                    {
                        if (Is("("))
                            ++depth;
                        if (Is(")"))
                        {
                            --depth;
                            if (!depth)
                                break;
                        }
                        attribute.Arguments.Add(_tree.SourceTokens[_at]);
                        ++_at;
                    }
                    if (!depth && Is(")"))
                        Next();
                    else
                        return Fail("Unclosed attribute arguments.");
                }
                section.Attributes.Add(static_cast<Source::Attribute&&>(attribute));
                if (Is("]"))
                    break;
                if (!Is(","))
                    return Fail("Expected ',' or ']' after an attribute.");
                Next();
            }
            if (!Is("]"))
                return Fail("Unclosed attribute section.");
            const size_t end = _at + 1;
            for (size_t n = first; n < end; ++n)
                section.Tokens.Add(_tree.SourceTokens[n]);
            Next();
            sections.Add(static_cast<Source::AttributeSection&&>(section));
        }
        return true;
    }
    bool Group(size_t& result, size_t first, bool readOnly, size_t depth)
    {
        TypeFormat::Node node;
        node.Form = TypeFormat::Kind::Group;
        node.FirstToken = first;
        node.ReadOnly = readOnly;
        Next();
        while (!Is("}"))
        {
            TypeFormat::Member member;
            member.Ordinal = node.Members.Count();
            member.FirstToken = _at;
            if (!Attributes(member.Attributes) || !Type(member.Type, depth + 1))
                return false;
            if (!Identifier())
                return Fail("Group member requires a name after its type.");
            member.HasName = true;
            member.Name = _tree.SourceTokens[_at].text;
            Next();
            member.EndToken = _at;
            for (const auto& old : node.Members)
                if (member.HasName && old.HasName && old.Name.Equals(member.Name))
                    return Fail("Duplicate group member name.");
            node.Members.Add(static_cast<TypeFormat::Member&&>(member));
            if (Is("}"))
                break;
            if (!Is(","))
                return Fail("Expected ',' or '}' after a group member.");
            Next();
            if (Is("}"))
                return Fail("Expected a group member after ','.");
        }
        Next();
        node.EndToken = _at;
        result = _tree.Nodes.Count();
        _tree.Nodes.Add(static_cast<TypeFormat::Node&&>(node));
        return true;
    }
    bool Type(size_t& result, size_t depth)
    {
        if (depth > 128)
            return Fail("Type format nesting exceeds 128 levels.");
        const size_t first = _at;
        bool readOnly = false;
        if (Is("const"))
        {
            readOnly = true;
            Next();
        }
        Text name;
        bool hasName = false;
        VEUtils::SharedObject<TemplateUse> specialization;
        if (Identifier())
        {
            if (!Name(name))
                return false;
            hasName = true;
        }
        if (hasName && Is("."))
        {
            for (int n = 0; n < 3; ++n)
            {
                if (!Is("."))
                    return Fail("Expected '...' after a type pack name.");
                name.Append(".");
                Next();
            }
        }
        if (hasName && Is("<"))
        {
            specialization = VEUtils::SharedObject<TemplateUse>(new TemplateUse());
            specialization->Name = name;
            name.Append("<");
            Next();
            if (Is(">"))
            {
                Next();
                name.Append(">");
            }
            else
                for (;;)
                {
                    TemplateUse::Argument argument;
                    if (_at < _tree.SourceTokens.Count() && _tree.SourceTokens[_at].kind == Token::Number)
                    {
                        argument.IsType = false;
                        argument.Value = _tree.SourceTokens[_at].text;
                        Next();
                        name.Append(argument.Value);
                    }
                    else
                    {
                        size_t child = 0;
                        if (!Type(child, depth + 1))
                            return false;
                        _tree.Rebuild();
                        argument.Type = _tree.SubType(child);
                        name.Append(_tree.Spelling(child));
                    }
                    specialization->Arguments.Add(static_cast<TemplateUse::Argument&&>(argument));
                    if (Is(">"))
                    {
                        Next();
                        name.Append(">");
                        break;
                    }
                    if (!Is(","))
                        return Fail("Expected ',' or '>' after a template argument.");
                    Next();
                    name.Append(",");
                }
        }
        if (Is("{") && (!hasName || name.Equals(Text("Wildcard")) || name.Equals(Text("wildcard"))))
        {
            if (!Group(result, first, readOnly, depth))
                return false;
        }
        else
        {
            if (!hasName)
                return Fail("Expected a type format.");
            TypeFormat::Node node;
            node.SourceName = name;
            node.Type = TypeInfo::FromName(name.CStr());
            node.Type.Template = specialization;
            if (readOnly && (node.Type.IsCoreValue() || node.Type.Type == TypeInfo::Kind::Boolean ||
                             node.Type.Type == TypeInfo::Kind::Pointer || node.Type.Type == TypeInfo::Kind::Bit))
                node.Type.IsLiteralType = true;
            node.FirstToken = first;
            node.EndToken = _at;
            node.ReadOnly = readOnly || node.Type.IsLiteralType;
            result = _tree.Nodes.Count();
            _tree.Nodes.Add(static_cast<TypeFormat::Node&&>(node));
        }
        if (_tree.Nodes[result].Type.Type == TypeInfo::Kind::Bit && Is("["))
        {
            Next();
            if (_at >= _tree.SourceTokens.Count() || _tree.SourceTokens[_at].kind != Token::Number)
                return Fail("A bit width must be a positive decimal count.");
            const Text count = _tree.SourceTokens[_at].text;
            Next();
            if (!Is("]"))
                return Fail("A bit field accepts exactly one width.");
            Next();
            if (Is("["))
                return Fail("Bit fields accept a single width; use bit[count] for a packed array.");
            auto& bit = _tree.Nodes[result];
            bit.Type.ArrayShape = Text("[");
            bit.Type.ArrayShape.Append(count);
            bit.Type.ArrayShape.Append("]");
            if (!bit.Type.PackedBitCount())
                return Fail("A bit width must be a positive decimal count within the target size range.");
            bit.EndToken = _at;
        }
        VEUtils::Array<size_t> arrays;
        while (Is("["))
        {
            if (Is("{"))
                return Fail("A group format must use the Wildcard inference marker.");
            TypeFormat::Node node;
            node.Form = TypeFormat::Kind::Array;
            node.FirstToken = first;
            node.Element = result;
            node.ReadOnly = readOnly;
            Next();
            if (Is("{"))
            {
                if (_tree.Nodes[result].Form != TypeFormat::Kind::Named || !_tree.Nodes[result].Type.IsWildcard())
                    return Fail("Inferred array groups must use Wildcard[{...}].");
                // Replace the inference marker; it is not a runtime Wildcard leaf.
                _tree.Nodes.RemoveAt(result);
                if (!Group(node.Element, _at, false, depth + 1))
                    return false;
                if (Identifier())
                {
                    // A name here is a stored group field in the element, not
                    // a type alias: items[i].Element.X must retain that step.
                    TypeFormat::Member field;
                    field.HasName = true;
                    field.Name = _tree.SourceTokens[_at].text;
                    field.Type = node.Element;
                    field.FirstToken = _tree.Nodes[node.Element].FirstToken;
                    field.Ordinal = 0;
                    Next();
                    field.EndToken = _at;
                    TypeFormat::Node wrapper;
                    wrapper.Form = TypeFormat::Kind::Group;
                    wrapper.IsArrayElementWrapper = true;
                    wrapper.FirstToken = field.FirstToken;
                    wrapper.EndToken = _at;
                    wrapper.Members.Add(static_cast<TypeFormat::Member&&>(field));
                    node.Element = _tree.Nodes.Count();
                    _tree.Nodes.Add(static_cast<TypeFormat::Node&&>(wrapper));
                }
                if (Is(","))
                {
                    Next();
                    if (Is("]"))
                        return Fail("Expected an array extent after ','.");
                }
                else if (!Is("]"))
                    return Fail("Expected ',' or ']' after the array element group.");
            }
            if (Is(","))
            {
                // Omitted rectangular extents retain rank for later inference.
                // [] is rank-one; [,] is rank-two; [,,] is rank-three.
                for (;;)
                {
                    TypeFormat::Extent extent;
                    extent.FirstToken = extent.EndToken = _at;
                    node.Dimensions.Add(static_cast<TypeFormat::Extent&&>(extent));
                    if (Is("]"))
                        break;
                    if (!Is(","))
                        return Fail("All omitted array extents must be empty.");
                    Next();
                }
            }
            else if (!Is("]"))
            {
                for (;;)
                {
                    if (_at >= _tree.SourceTokens.Count())
                        return Fail("Unclosed array format.");
                    const auto& token = _tree.SourceTokens[_at];
                    TypeFormat::Extent extent;
                    extent.FirstToken = _at;
                    extent.Spelling = token.text;
                    if (token.kind == Token::Identifier)
                        extent.IsParameter = true;
                    else if (token.kind == Token::Number)
                    {
                        if (token.text.IsEmpty())
                            return Fail("Expected an array extent.");
                        for (size_t n = 0; n < token.text.Length(); ++n)
                        {
                            const char c = token.text[n];
                            if (c < '0' || c > '9' || extent.Value > (UINT64_MAX - uint64_t(c - '0')) / 10)
                                return Fail("Array extents must be unsigned decimal counts or compile-time names.");
                            extent.Value = extent.Value * 10 + uint64_t(c - '0');
                        }
                    }
                    else
                        return Fail("Expected an array extent or an inferred group element.");
                    if (!extent.IsParameter && !extent.Value)
                        return Fail("Array extents must be positive.");
                    Next();
                    extent.EndToken = _at;
                    node.Dimensions.Add(static_cast<TypeFormat::Extent&&>(extent));
                    if (Is("]"))
                        break;
                    if (!Is(","))
                        return Fail("Expected ',' or ']' after an array extent.");
                    Next();
                }
            }
            if (!Is("]"))
                return Fail("Unclosed array format.");
            Next();
            node.EndToken = _at;
            result = _tree.Nodes.Count();
            arrays.Add(result);
            _tree.Nodes.Add(static_cast<TypeFormat::Node&&>(node));
        }
        // Suffixes are written outermost first: T[2][] has two dynamic rows.
        // Array nodes remain in child-before-parent order for Rebuild().
        for (size_t a = 0, b = arrays.Count(); a < b && a < --b; ++a)
        {
            auto dimensions = static_cast<decltype(TypeFormat::Node().Dimensions)&&>(_tree.Nodes[arrays[a]].Dimensions);
            _tree.Nodes[arrays[a]].Dimensions = static_cast<decltype(dimensions)&&>(_tree.Nodes[arrays[b]].Dimensions);
            _tree.Nodes[arrays[b]].Dimensions = static_cast<decltype(dimensions)&&>(dimensions);
        }
        return true;
    }
    TypeFormatParser(TypeFormat& tree, Text& error) : _tree(tree), _error(error) {}

public:
    static bool Prefix(const Tokens& tokens, size_t first, TypeInfo& output, size_t& end, Text& error)
    {
        TypeFormat tree;
        for (size_t n = first; n < tokens.Count(); ++n)
            tree.SourceTokens.Add(tokens[n]);
        TypeFormatParser parser(tree, error);
        parser._at = parser.Skip(0);
        if (!parser.Type(tree.Root, 0))
            return false;
        end = first + parser._at;
        tree.Rebuild();
        output = tree.Nodes[tree.Root].Type;
        output.Format = VEUtils::SharedObject<TypeFormat>(new TypeFormat(static_cast<TypeFormat&&>(tree)));
        return true;
    }
    static bool Parse(const Tokens& tokens, TypeInfo& output, Text& error, bool forceArrayDescriptor = false)
    {
        error = Text();
        TypeFormat tree;
        for (const auto& token : tokens)
            if (token.kind != Token::EndOfFile)
            {
                tree.SourceTokens.Add(token);
                tree.SourceText.Append(token.text);
            }
        TypeFormatParser parser(tree, error);
        parser._at = parser.Skip(0);
        if (!parser.Type(tree.Root, 0))
            return false;
        if (parser._at != tree.SourceTokens.Count())
            return parser.Fail("Unexpected token after the type format.");
        tree.Rebuild();
        TypeInfo result = tree.Nodes[tree.Root].Type;
        // Preserve the established compact representation for scalar and 1-D
        // fixed scalar arrays. Dynamic/erased arrays use descriptors. Existing backend code strips ArrayShape to obtain the
        // element type; it must not inherit a stale composite tree afterwards.
        if (tree.NeedsDescriptor(tree.Root) ||
            (forceArrayDescriptor && tree.Nodes[tree.Root].Form == TypeFormat::Kind::Array))
            result.Format = VEUtils::SharedObject<TypeFormat>(new TypeFormat(static_cast<TypeFormat&&>(tree)));
        output = static_cast<TypeInfo&&>(result);
        return true;
    }
    static bool Parse(const Text& text, TypeInfo& output, Text& error)
    {
        return Parse(Tokenizer::Tokenize(text), output, error);
    }
};

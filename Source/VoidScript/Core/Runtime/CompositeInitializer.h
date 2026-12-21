#pragma once
#include "../Graph/Variable.h"
#include "../Text/TypeFormatParser.h"
// Shared initializer projection for VM storage and native aggregate emission.
class CompositeInitializer
{
public:
    using Text = TypeFormat::Text;
    using Value = VariableDeclaration::Value;
    using Values = VEUtils::Array<const Value*>;
    using BitBytes = VEUtils::Array<unsigned char>;
    static bool BitLiteral(const Value& value, bool& one)
    {
        if (value.IsArray || value.IsGroup)
            return false;
        Text text;
        for (const auto& token : value.Tokens)
            if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                text.Append(token.text);
        while (text.Length() > 2 && text[0] == '(' && text[text.Length() - 1] == ')')
            text = text.Substring(1, text.Length() - 2);
        one = text.Equals(Text("true")) || text.Equals(Text("1"));
        return one || text.Equals(Text("false")) || text.Equals(Text("0"));
    }
    static bool PackBits(const TypeInfo& type, const Value& value, BitBytes* output, Text& error)
    {
        const bool array = !type.ArrayShape.IsEmpty();
        if (array && (!value.IsArray || value.Elements.Count() > type.PackedBitCount()))
        {
            error = Text("Packed bit initializer requires a list within its declared width.");
            return false;
        }
        const size_t count = array ? value.Elements.Count() : 1;
        if (output)
        {
            output->Clear();
            if (!output->Resize(count / 8 + (count % 8 != 0)))
            {
                error = Text("Cannot allocate packed bit initializer.");
                return false;
            }
        }
        for (size_t n = 0; n < count; ++n)
        {
            bool one = false;
            const auto* bit = array ? value.Elements[n].Get() : &value;
            if (!bit || !BitLiteral(*bit, one))
            {
                error = Text("Bit literals must be true, false, 0 or 1.");
                return false;
            }
            if (one && output)
                (*output)[n / 8] |= static_cast<unsigned char>(1u << (n % 8));
        }
        return true;
    }
    static uint64_t BitWord(const BitBytes& bytes)
    {
        uint64_t word = 0;
        for (size_t n = 0; n < bytes.Count() && n < 8; ++n)
            word |= uint64_t(bytes[n]) << (8 * n);
        return word;
    }
    static bool SingleFieldArray(const TypeFormat& tree, size_t root)
    {
        const auto& node = tree.Nodes[root];
        return node.Form == TypeFormat::Kind::Array && tree.Nodes[node.Element].Form == TypeFormat::Kind::Group &&
               tree.Nodes[node.Element].Members.Count() == 1;
    }
    static const Value* MemberValue(const TypeFormat::Node& node, const Value* value, size_t ordinal)
    {
        if (!value)
            return nullptr;
        if (node.Members.Count() == 1 && !value->IsGroup)
            return ordinal ? nullptr : value;
        return ordinal < value->Elements.Count() ? value->Elements[ordinal].Get() : nullptr;
    }
    // Syntax-level shape checks run even when every extent is already known or
    // omitted. Symbol/type binding of non-literal expressions belongs later.
    static bool ScalarInitializer(const TypeInfo& type, const Value* value, Text& error)
    {
        if (!value)
            return true;
        if (type.Type == TypeInfo::Kind::Bit)
            return PackBits(type, *value, nullptr, error);
        const bool scalar = type.IsNumeric() || type.IsCharacter() || type.Type == TypeInfo::Kind::Boolean;
        if (!scalar)
            return true;
        if (value->IsArray || value->IsGroup)
        {
            error = Text("Scalar initializer cannot use array or group syntax.");
            return false;
        }
        VEUtils::Array<Tokenizer::Token> tokens;
        for (const auto& token : value->Tokens)
            if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                tokens.Add(token);
        size_t literal = 0;
        if (tokens.Count() == 2 && tokens[0].kind == Tokenizer::Token::Identifier &&
            (tokens[0].text.Equals(Text("u")) || tokens[0].text.Equals(Text("u8"))) &&
            (tokens[1].kind == Tokenizer::Token::String || tokens[1].kind == Tokenizer::Token::Character))
            literal = 1;
        if (tokens.Count() != literal + 1)
            return true;
        const auto& token = tokens[literal];
        const bool boolean = token.text.Equals(Text("true")) || token.text.Equals(Text("false"));
        if (type.Type == TypeInfo::Kind::Boolean &&
            (token.kind == Tokenizer::Token::Number || token.kind == Tokenizer::Token::String ||
             token.kind == Tokenizer::Token::Character))
        {
            error = Text("Boolean initializer requires a bool value.");
            return false;
        }
        if ((type.IsNumeric() || type.IsCharacter()) && (boolean || token.kind == Tokenizer::Token::String))
        {
            error = Text("Initializer literal does not match the scalar element type.");
            return false;
        }
        return true;
    }
    static bool ValidateShape(const TypeFormat& tree, size_t index, const Value* input, Text& error, size_t depth = 0)
    {
        if (!input)
            return true;
        if (depth > 128)
        {
            error = Text("Initializer shape nesting is too deep.");
            return false;
        }
        const auto& node = tree.Nodes[index];
        if (node.Form == TypeFormat::Kind::Named)
            return ScalarInitializer(node.Type, input, error);
        if (node.Form == TypeFormat::Kind::Group)
        {
            if (input->IsArray || (!input->IsGroup && node.Members.Count() != 1) ||
                (input->IsGroup && input->Elements.Count() > node.Members.Count()))
            {
                error = Text("Group initializer must use {...} in member order.");
                return false;
            }
            for (size_t n = 0; n < node.Members.Count(); ++n)
                if (!ValidateShape(tree, node.Members[n].Type, MemberValue(node, input, n), error, depth + 1))
                    return false;
            return true;
        }
        Value storage;
        const Value* value = input;
        if (!NormalizeText(tree.SubType(index), input, storage, value, error))
            return false;
        if (!value->IsArray && !(value->IsGroup && SingleFieldArray(tree, index)))
        {
            error = Text("Array initializer must use [...]; a scalar cannot initialize an array.");
            return false;
        }
        const size_t rank = node.Dimensions.Count() ? node.Dimensions.Count() : 1;
        bool fixed = true;
        size_t capacity = 1;
        for (const auto& dim : node.Dimensions)
        {
            if (dim.IsParameter || !dim.Value)
                fixed = false;
            else if (dim.Value > SIZE_MAX / capacity)
            {
                error = Text("Array initializer dimensions overflow.");
                return false;
            }
            else
                capacity *= size_t(dim.Value);
        }
        bool rows = false;
        for (const auto& item : value->Elements)
        {
            rows = rows || item->IsArray;
            if (rank > 1 && CharacterArray(tree.SubType(index)))
                for (const auto& token : item->Tokens)
                    rows = rows || token.kind == Tokenizer::Token::String;
        }
        // Explicit rectangular extents also permit a flat initializer; inferable
        // dimensions need nested rows so each axis has an unambiguous count.
        if (rank > 1 && fixed && !rows)
        {
            if (value->Elements.Count() > capacity)
            {
                error = Text("Too many array initializer elements.");
                return false;
            }
            for (const auto& item : value->Elements)
                if (!ValidateShape(tree, node.Element, item.Get(), error, depth + 1))
                    return false;
            return true;
        }
        const auto row = [&](auto&& self, const Value* original, size_t axis) -> bool
        {
            Value text;
            const Value* current = original;
            if (axis && CharacterArray(tree.SubType(index)) &&
                !NormalizeText(tree.SubType(index), original, text, current, error))
                return false;
            if (!current->IsArray && !(axis == 0 && current->IsGroup && SingleFieldArray(tree, index)))
            {
                error = Text("Initializer nesting does not match rectangular array rank.");
                return false;
            }
            if (node.Dimensions.Count() && !node.Dimensions[axis].IsParameter && node.Dimensions[axis].Value &&
                current->Elements.Count() > node.Dimensions[axis].Value)
            {
                error = Text("Initializer row exceeds its declared array dimension.");
                return false;
            }
            for (const auto& child : current->Elements)
                if (axis + 1 < rank)
                {
                    if (!self(self, child.Get(), axis + 1))
                        return false;
                }
                else if (!ValidateShape(tree, node.Element, child.Get(), error, depth + 1))
                    return false;
            return true;
        };
        return row(row, value, 0);
    }
    // Resolve literal-local extent names without changing source tokens. A child
    // used with unequal sizes is represented by its own dynamic descriptor.
    static bool Infer(TypeInfo& type, const Value* input, Text& error)
    {
        if (!input)
            return true;
        if (!type.Format && !type.IsArray())
            return ScalarInitializer(type, input, error);
        TypeInfo descriptor = type;
        if (!descriptor.Format)
        {
            Text spelling(type.IsLiteralType ? "const " : "");
            spelling.Append(type.Name);
            spelling.Append(type.ArrayShape);
            if (!TypeFormatParser::Parse(Tokenizer::Tokenize(spelling), descriptor, error, true))
                return false;
        }
        if (!ValidateShape(*descriptor.Format, descriptor.Format->Root, input, error))
            return false;
        bool needsInference = false;
        for (const auto& node : descriptor.Format->Nodes)
            for (const auto& dim : node.Dimensions)
                needsInference = needsInference || dim.IsParameter || !dim.Value;
        if (!needsInference)
            return true;
        auto tree = VEUtils::SharedObject<TypeFormat>(new TypeFormat(*descriptor.Format));
        Values values;
        values.Add(input);
        const auto visit = [&](auto&& self, size_t index, const Values& inputs) -> bool
        {
            auto& node = tree->Nodes[index];
            if (node.Form == TypeFormat::Kind::Named)
                return true;
            if (node.Form == TypeFormat::Kind::Group)
            {
                for (size_t n = 0; n < node.Members.Count(); ++n)
                {
                    Values children;
                    for (const auto* value : inputs)
                        if (value)
                            children.Add(MemberValue(node, value, n));
                    if (!self(self, node.Members[n].Type, children))
                        return false;
                }
                return true;
            }
            bool inferred = false;
            for (const auto& dim : node.Dimensions)
                inferred = inferred || dim.IsParameter || !dim.Value;
            VEUtils::Array<size_t> counts;
            counts.Resize(node.Dimensions.Count() ? node.Dimensions.Count() : 1);
            bool first = true;
            Values elements;
            for (const auto* original : inputs)
            {
                if (!original)
                    continue;
                Value normalized;
                const Value* value = original;
                if (!NormalizeText(tree->SubType(index), original, normalized, value, error))
                    return false;
                if (!value->IsArray && !(value->IsGroup && SingleFieldArray(*tree, index)))
                    continue;
                const size_t rank = node.Dimensions.Count() ? node.Dimensions.Count() : 1;
                const auto dimensions = [&](auto&& walk, const Value& row, size_t depth) -> bool
                {
                    Value text;
                    const Value* current = &row;
                    if (depth && CharacterArray(tree->SubType(index)) &&
                        !NormalizeText(tree->SubType(index), &row, text, current, error))
                        return false;
                    const size_t count = current->Elements.Count();
                    if (first)
                        counts[depth] = count;
                    else if (counts[depth] != count)
                    {
                        if (depth == 1 && rank == 2 && current != &row)
                        {
                            if (counts[depth] < count)
                                counts[depth] = count;
                        }
                        else if (!(depth == 0 && rank == 1))
                        {
                            error = Text("Inferred rectangular array dimensions require equal row lengths.");
                            return false;
                        }
                    }
                    if (depth + 1 == rank)
                    {
                        if (current == &row)
                            for (const auto& child : current->Elements)
                                elements.Add(child.Get());
                        return true;
                    }
                    bool firstRow = first;
                    for (const auto& child : current->Elements)
                    {
                        first = firstRow;
                        if (!walk(walk, *child, depth + 1))
                            return false;
                        firstRow = false;
                    }
                    return true;
                };
                if (!dimensions(dimensions, *value, 0))
                    return false;
                first = false;
            }
            if (inferred)
            {
                if (first)
                {
                    error = Text("Cannot infer array dimensions without an initializer: ");
                    error.Append(tree->Spelling(index));
                    return false;
                }
                if (index != tree->Root && node.Dimensions.Count() == 1)
                    node.Dimensions.Clear();
                else
                    for (size_t n = 0; n < node.Dimensions.Count(); ++n)
                        if (node.Dimensions[n].IsParameter || !node.Dimensions[n].Value)
                        {
                            if (!counts[n])
                            {
                                error = Text("Empty inferred arrays require explicit dimensions.");
                                return false;
                            }
                            node.Dimensions[n].Value = counts[n];
                            node.Dimensions[n].Spelling = TypeFormat::Index(counts[n]);
                            node.Dimensions[n].IsParameter = false;
                        }
            }
            // Text normalization temporaries above cannot be retained as children;
            // character leaves need no further recursive shape inference.
            if (tree->Nodes[node.Element].Form == TypeFormat::Kind::Named)
                return true;
            return self(self, node.Element, elements);
        };
        if (!visit(visit, tree->Root, values))
            return false;
        tree->Rebuild();
        type = tree->Nodes[tree->Root].Type;
        type.Format = tree;
        return true;
    }
    static bool CharacterArray(const TypeInfo& type)
    {
        if (!type.IsArray() && !type.Format)
            return false;
        if (!type.Format)
            return type.IsCharacterArray();
        const auto& tree = *type.Format;
        const auto& node = tree.Nodes[tree.Root];
        return node.Form == TypeFormat::Kind::Array && tree.Nodes[node.Element].Form == TypeFormat::Kind::Named &&
               tree.Nodes[node.Element].Type.IsCharacter();
    }
    // Convert text rows to ordinary scalar array initializers. VM and native
    // generation consume the same decoded code units, including a terminator.
    static bool NormalizeText(
        const TypeInfo& type, const Value* input, Value& storage, const Value*& output, Text& error)
    {
        output = input;
        if (!input || input->IsArray || !CharacterArray(type))
            return true;
        VEUtils::Array<Tokenizer::Token> tokens;
        for (const auto& token : input->Tokens)
            if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                tokens.Add(token);
        size_t at = 0;
        Text prefix;
        if (tokens.Count() && tokens[0].kind == Tokenizer::Token::Identifier)
        {
            prefix = tokens[0].text;
            ++at;
        }
        if (at >= tokens.Count() || tokens.Count() != at + 1 || tokens[at].kind != Tokenizer::Token::String ||
            (!prefix.IsEmpty() && !prefix.Equals(Text("u")) && !prefix.Equals(Text("u8"))))
        {
            error = Text("Character array initializer requires [...] or a text literal.");
            return false;
        }
        const bool wide = type.Format ? type.Format->Nodes[type.Format->Nodes[type.Format->Root].Element].Type.Type ==
                                            TypeInfo::Kind::CharShort
                                      : type.Type == TypeInfo::Kind::CharShort;
        if ((prefix.Equals(Text("u")) && !wide) || (prefix.Equals(Text("u8")) && wide))
        {
            error = Text("Text literal prefix does not match the character array encoding.");
            return false;
        }
        storage = Value();
        storage.IsArray = true;
        const auto unit = [&](uint32_t value)
        {
            auto child = VEUtils::SharedObject<Value>(new Value());
            Tokenizer::Token token{};
            token.kind = Tokenizer::Token::Number;
            char number[32];
            snprintf(number, sizeof(number), "%u%s", static_cast<unsigned int>(value), wide ? "us" : "b");
            token.text = Text(number);
            child->Tokens.Add(token);
            storage.Elements.Add(child);
        };
        const auto codepoint = [&](uint32_t value) -> bool
        {
            if (value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
                return false;
            if (wide)
            {
                if (value < 0x10000)
                    unit(value);
                else
                {
                    value -= 0x10000;
                    unit(0xd800 + (value >> 10));
                    unit(0xdc00 + (value & 1023));
                }
            }
            else if (value < 0x80)
                unit(value);
            else if (value < 0x800)
            {
                unit(0xc0 | (value >> 6));
                unit(0x80 | (value & 63));
            }
            else if (value < 0x10000)
            {
                unit(0xe0 | (value >> 12));
                unit(0x80 | ((value >> 6) & 63));
                unit(0x80 | (value & 63));
            }
            else
            {
                unit(0xf0 | (value >> 18));
                unit(0x80 | ((value >> 12) & 63));
                unit(0x80 | ((value >> 6) & 63));
                unit(0x80 | (value & 63));
            }
            return true;
        };
        const auto hex = [](char c) -> int
        {
            return c >= '0' && c <= '9'   ? c - '0'
                   : c >= 'a' && c <= 'f' ? c - 'a' + 10
                   : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                          : -1;
        };
        const Text& literal = tokens[at].text;
        const size_t end = literal.Length() - 1;
        if (literal.Length() < 2 || literal[0] != '"' || literal[end] != '"')
        {
            error = Text("Unclosed text literal.");
            return false;
        }
        for (size_t n = 1; n < end;)
        {
            uint32_t value = static_cast<unsigned char>(literal[n++]);
            bool rawUnit = false;
            if (value == '\\')
            {
                if (n >= end)
                {
                    error = Text("Incomplete text escape.");
                    return false;
                }
                const char escape = literal[n++];
                switch (escape)
                {
                case '\\':
                    value = '\\';
                    break;
                case '"':
                    value = '"';
                    break;
                case '\'':
                    value = '\'';
                    break;
                case 'n':
                    value = '\n';
                    break;
                case 'r':
                    value = '\r';
                    break;
                case 't':
                    value = '\t';
                    break;
                case '0':
                    value = 0;
                    break;
                case 'a':
                    value = 7;
                    break;
                case 'b':
                    value = 8;
                    break;
                case 'f':
                    value = 12;
                    break;
                case 'v':
                    value = 11;
                    break;
                case 'u':
                case 'U':
                case 'x':
                {
                    const size_t digits = escape == 'u' ? 4 : escape == 'U' ? 8 : wide ? 4 : 2;
                    value = 0;
                    size_t read = 0;
                    while (n < end && read < digits && hex(literal[n]) >= 0)
                    {
                        value = (value << 4) | uint32_t(hex(literal[n++]));
                        ++read;
                    }
                    if (!read || (escape != 'x' && read != digits))
                    {
                        error = Text("Invalid hexadecimal text escape.");
                        return false;
                    }
                    rawUnit = escape == 'x';
                    break;
                }
                default:
                    error = Text("Unsupported text escape.");
                    return false;
                }
            }
            else if (value >= 0x80)
            {
                const uint32_t first = value;
                size_t remaining = first >= 0xc2 && first <= 0xdf   ? 1
                                   : first >= 0xe0 && first <= 0xef ? 2
                                   : first >= 0xf0 && first <= 0xf4 ? 3
                                                                    : 0;
                if (!remaining || end - n < remaining)
                {
                    error = Text("Invalid UTF-8 text literal.");
                    return false;
                }
                const uint32_t minimum = remaining == 1 ? 0x80 : remaining == 2 ? 0x800 : 0x10000;
                value = first & ((1u << (6 - remaining)) - 1);
                while (remaining--)
                {
                    uint32_t next = static_cast<unsigned char>(literal[n++]);
                    if ((next & 0xc0) != 0x80)
                    {
                        error = Text("Invalid UTF-8 continuation.");
                        return false;
                    }
                    value = (value << 6) | (next & 63);
                }
                if (value < minimum)
                {
                    error = Text("Overlong UTF-8 sequence.");
                    return false;
                }
            }
            if (rawUnit)
                unit(value);
            else if (!codepoint(value))
            {
                error = Text("Invalid Unicode code point.");
                return false;
            }
        }
        unit(0);
        output = &storage;
        return true;
    }
    static bool Expand(const TypeFormat& tree, size_t root, const Value& value, Values& slots, Text& error)
    {
        slots.Clear();
        const auto& shape = tree.Nodes[root];
        size_t count = 0;
        if (!value.IsArray && !(value.IsGroup && SingleFieldArray(tree, root)))
        {
            error = Text("Array initializer must use [...]; single-field record arrays also accept {...}.");
            return false;
        }
        if (!tree.FixedCount(root, count))
        {
            error = Text("Resolve array extents before initializing storage.");
            return false;
        }
        // A nested array is one owned element. Its initializer must survive for
        // that child's own shape/count processing, rather than flattening rows.
        if (tree.Nodes[shape.Element].Form == TypeFormat::Kind::Array)
        {
            if (count && value.Elements.Count() > count)
            {
                error = Text("Too many array initializer elements.");
                return false;
            }
            for (const auto& item : value.Elements)
            {
                if (!item->IsArray && !CharacterArray(tree.SubType(shape.Element)))
                {
                    error = Text("Array-of-arrays elements require [...] initializers.");
                    return false;
                }
                slots.Add(item.Get());
            }
            return true;
        }
        bool rows = false;
        for (const auto& item : value.Elements)
            if (item->IsArray)
                rows = true;
        if (!rows)
        {
            if (count && value.Elements.Count() > count)
            {
                error = Text("Too many array initializer elements.");
                return false;
            }
            for (const auto& item : value.Elements)
                slots.Add(item.Get());
            return true;
        }
        if (shape.Dimensions.Count() < 2)
        {
            error = Text("Nested initializer rows require a multidimensional shape.");
            return false;
        }
        size_t position = 0;
        const auto row = [&](auto&& self, const Value& v, size_t dimension) -> bool
        {
            const size_t extent = size_t(shape.Dimensions[dimension].Value);
            if (!v.IsArray || v.Elements.Count() > extent)
            {
                error = Text("Initializer row exceeds or does not match its array dimension.");
                return false;
            }
            size_t stride = 1;
            for (size_t n = dimension + 1; n < shape.Dimensions.Count(); ++n)
                stride *= size_t(shape.Dimensions[n].Value);
            for (size_t n = 0; n < extent; ++n)
            {
                if (n >= v.Elements.Count())
                {
                    position += stride;
                    continue;
                }
                const auto& child = *v.Elements[n];
                if (dimension + 1 < shape.Dimensions.Count())
                {
                    if (!self(self, child, dimension + 1))
                        return false;
                }
                else
                {
                    if (child.IsArray)
                    {
                        error = Text("Initializer has more row levels than its declared shape.");
                        return false;
                    }
                    while (slots.Count() < position)
                        slots.Add(nullptr);
                    slots.Add(&child);
                    ++position;
                }
            }
            return true;
        };
        return row(row, value, 0);
    }
};

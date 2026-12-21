#pragma once
#include "AttributeValidation.h"
#include "../ASM/MemoryLayout.h"
#include <errno.h>
#include <float.h>

// Declaration initializers are checked after name/type resolution, independently
// of VM initialization and C++ emission. No initializer is executed here.
struct InitializerValidation
{
    using Text = FunctionLookup::Text;
    using Value = VariableDeclaration::Value;
    using Tokens = TypeFormat::Tokens;
    using Values = CompositeInitializer::Values;
    static Text Spelling(const TypeInfo& type)
    {
        if (type.Format)
            return type.Format->Spelling(type.Format->Root);
        Text text = type.Name;
        text.Append(type.ArrayShape);
        return text;
    }
    static Tokens Significant(const Value& value)
    {
        Tokens tokens;
        for (const auto& token : value.Tokens)
            if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                tokens.Add(token);
        size_t first = 0;
        for (size_t n = 0; n < value.Attributes.Count() && first < tokens.Count(); ++n)
        {
            if (!tokens[first].text.Equals(Text("[")))
                break;
            size_t depth = 1;
            ++first;
            while (first < tokens.Count() && depth)
            {
                if (tokens[first].text.Equals(Text("[")))
                    ++depth;
                else if (tokens[first].text.Equals(Text("]")))
                    --depth;
                ++first;
            }
        }
        Tokens result;
        for (size_t n = first; n < tokens.Count(); ++n)
            result.Add(tokens[n]);
        while (result.Count() > 1 && result[0].text.Equals(Text("(")))
        {
            size_t nesting = 0, close = SIZE_MAX;
            for (size_t n = 0; n < result.Count(); ++n)
            {
                if (result[n].text.Equals(Text("(")))
                    ++nesting;
                else if (result[n].text.Equals(Text(")")) && !--nesting)
                {
                    close = n;
                    break;
                }
            }
            if (close != result.Count() - 1)
                break;
            Tokens inner;
            for (size_t n = 1; n < close; ++n)
                inner.Add(result[n]);
            result = static_cast<Tokens&&>(inner);
        }
        return result;
    }
    static bool Fail(const TypeInfo& expected, const TypeInfo& actual, Text& error)
    {
        error = Text("Initializer expects ");
        error.Append(Spelling(expected));
        error.Append(", got ");
        error.Append(Spelling(actual));
        error.Append(".");
        return false;
    }
    static bool Compatible(
        const Source& source, const IContainer* scope, const TypeInfo& expected, const TypeInfo& actual, bool literal)
    {
        if (expected.IsWildcard() || expected.AcceptsCategory(actual))
            return true;
        if (expected.Type == TypeInfo::Kind::Pointer || expected.Type == TypeInfo::Kind::Event ||
            expected.Type == TypeInfo::Kind::Graph)
        {
            if (literal && actual.Type == TypeInfo::Kind::Pointer)
                return true;
        }
        if (expected.Format || actual.Format || expected.IsArray() || actual.IsArray())
        {
            if (!expected.IsArray() || !actual.IsArray())
                return false;
            if (expected.Format && actual.Format)
                return expected.Format->Nodes[expected.Format->Root].Key.Equals(
                    actual.Format->Nodes[actual.Format->Root].Key);
            return expected.Name.Equals(actual.Name) &&
                   (expected.ArrayShape.Equals(Text("[]")) || expected.ArrayShape.Equals(actual.ArrayShape));
        }
        MemoryLayout::Info target, input;
        const auto primitive = [&](const TypeInfo& type, MemoryLayout::Info& layout) -> TypeInfo
        {
            if (MemoryLayout::Get(type, &source, scope, layout) && layout.Primitive.IsBuiltin())
                return layout.Primitive;
            return type;
        };
        const auto to = primitive(expected, target), from = primitive(actual, input);
        if (literal)
        {
            if (to.Type == TypeInfo::Kind::Boolean)
                return from.Type == TypeInfo::Kind::Boolean;
            if (to.IsFloatingPoint())
                return from.IsNumeric();
            if (to.IsInteger())
                return from.IsInteger();
            if (to.IsCharacter())
                return from.IsCharacter() || from.IsInteger();
        }
        if (expected.SymbolId && actual.SymbolId)
            return expected.Type == actual.Type && expected.SymbolId == actual.SymbolId;
        return expected.Type == actual.Type && expected.Name.Equals(actual.Name);
    }
    static bool LiteralRange(const Source& source,
                             const IContainer* scope,
                             const TypeInfo& expected,
                             const TypeInfo& actual,
                             const Text& raw,
                             Text& error)
    {
        MemoryLayout::Info layout;
        auto target = expected;
        if (MemoryLayout::Get(expected, &source, scope, layout) && layout.Primitive.IsBuiltin())
            target = layout.Primitive;
        if (target.IsFloatingPoint() && actual.IsNumeric())
        {
            char* end = nullptr;
            const double number = VEUtils::ParseDouble(raw.CStr(), &end);
            const double limit = target.Type == TypeInfo::Kind::Half    ? 65504.0
                                 : target.Type == TypeInfo::Kind::Float ? double(FLT_MAX)
                                                                        : DBL_MAX;
            if (number > limit || number < -limit)
            {
                error = Text("Initializer literal is out of range for ");
                error.Append(Spelling(expected));
                error.Append(" (literal ");
                error.Append(raw);
                error.Append(")");
                return false;
            }
        }
        if (!(target.IsInteger() || target.IsCharacter()) || !actual.IsInteger())
            return true;
        const char* text = raw.CStr();
        const bool negative = *text == '-';
        if (*text == '-' || *text == '+')
            ++text;
        int base = 10;
        if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
        {
            base = 16;
            text += 2;
        }
        else if (text[0] == '0' && (text[1] == 'b' || text[1] == 'B') && (text[2] == '0' || text[2] == '1'))
        {
            base = 2;
            text += 2;
        }
        char* end = nullptr;
        errno = 0;
        const uint64_t magnitude = strtoull(text, &end, base);
        const unsigned bits = target.BitWidth();
        const uint64_t maximum = target.IsSignedInteger() ? (UINT64_C(1) << (bits - 1)) - (negative ? 0 : 1)
                                 : bits == 64             ? UINT64_MAX
                                                          : (UINT64_C(1) << bits) - 1;
        if (errno == ERANGE || end == text || !bits || magnitude > maximum ||
            (negative && !target.IsSignedInteger() && magnitude))
        {
            error = Text("Initializer literal is out of range for ");
            error.Append(Spelling(expected));
            error.Append(" (literal ");
            error.Append(raw);
            error.Append(")");
            return false;
        }
        return true;
    }
    static bool ValueType(const Source& source,
                          const IContainer* scope,
                          const TypeInfo& input,
                          const Value* value,
                          Text& error,
                          size_t depth = 0)
    {
        if (!value)
            return true;
        if (depth > 128)
        {
            error = Text("Initializer type nesting is too deep.");
            return false;
        }
        const auto type = input.IsLiteralType ? input : FunctionLookup(source, scope).ResolveType(input);
        if (type.Type == TypeInfo::Kind::Unresolved)
            return true; // Rechecked after specialization.
        if (type.Type == TypeInfo::Kind::Bit)
            return CompositeInitializer::PackBits(type, *value, nullptr, error);
        if (type.Format || type.IsArray())
        {
            TypeInfo format = type;
            if (!format.Format)
            {
                Text spelling = Spelling(type);
                if (!TypeFormatParser::Parse(Tokenizer::Tokenize(spelling), format, error, true))
                    return false;
            }
            const auto& tree = *format.Format;
            const auto& node = tree.Nodes[tree.Root];
            if (node.Form == TypeFormat::Kind::Array)
            {
                Value normalized;
                const Value* initial = value;
                if (!CompositeInitializer::NormalizeText(format, value, normalized, initial, error))
                    return false;
                if (!CompositeInitializer::ValidateShape(tree, tree.Root, initial, error))
                    return false;
                Values items;
                // Dynamic arrays have no fixed extent; their lexical elements
                // remain separate values. Fixed rectangular arrays are expanded
                // using the same shape projection as both execution backends.
                size_t count = 0;
                if (tree.FixedCount(tree.Root, count))
                {
                    if (!CompositeInitializer::Expand(tree, tree.Root, *initial, items, error))
                        return false;
                }
                else
                    for (const auto& item : initial->Elements)
                        items.Add(item.Get());
                const auto element = tree.SubType(node.Element);
                for (const auto* item : items)
                    if (!ValueType(source, scope, element, item, error, depth + 1))
                        return false;
                return true;
            }
            if (node.Form == TypeFormat::Kind::Group)
            {
                if (!CompositeInitializer::ValidateShape(tree, tree.Root, value, error))
                    return false;
                for (size_t n = 0; n < node.Members.Count(); ++n)
                    if (!ValueType(source,
                                   scope,
                                   tree.SubType(node.Members[n].Type),
                                   CompositeInitializer::MemberValue(node, value, n),
                                   error,
                                   depth + 1))
                        return false;
                return true;
            }
        }
        const auto* declaration = dynamic_cast<const StructDeclaration*>(MemoryLayout::Find(&source, type.Name));
        if (declaration && declaration->IsUnion)
            return true; // Existing union-initializer check owns this diagnostic.
        if (declaration && declaration->HasLiteralBase && !type.IsLiteralType)
            return ValueType(source, scope, declaration->LiteralBase, value, error, depth + 1);
        if (value->IsGroup && declaration)
        {
            for (const auto& field : declaration->Fields)
                if (static_cast<const VariableDeclaration*>(field.Get())->UnionGroup)
                    return true;
            size_t ordinal = 0;
            const auto members = [&](auto&& self, const StructDeclaration& structure, size_t level) -> bool
            {
                if (level > 64)
                {
                    error = Text("Recursive initializer type.");
                    return false;
                }
                for (size_t n = 0; n < structure.Fields.Count(); ++n)
                {
                    const auto* field = structure.GetField(n);
                    const Value* child = ordinal < value->Elements.Count() ? value->Elements[ordinal].Get() : nullptr;
                    ++ordinal;
                    if (!ValueType(source, &structure, field->DeclaredType, child, error, depth + 1))
                        return false;
                }
                for (const auto& base : structure.BaseTypes)
                {
                    const auto resolved = FunctionLookup(source, &structure).ResolveType(base);
                    const auto* parent =
                        dynamic_cast<const StructDeclaration*>(MemoryLayout::Find(&source, resolved.Name));
                    if (parent && !self(self, *parent, level + 1))
                        return false;
                }
                return true;
            };
            if (!members(members, *declaration, 0))
                return false;
            if (value->Elements.Count() > ordinal)
            {
                error = Text("Too many struct initializer values.");
                return false;
            }
            return true;
        }
        if (value->IsArray || value->IsGroup)
        {
            error = Text("Aggregate initializer does not match ");
            error.Append(Spelling(type));
            return false;
        }
        auto tokens = Significant(*value);
        TypeInfo actual;
        if (!AttributeValidation::ExpressionType(source, tokens, scope, type, actual, error))
        {
            if (type.Type == TypeInfo::Kind::Event)
            {
                Text name;
                for (const auto& token : tokens)
                    name.Append(token.text);
                if (FunctionLookup(source, scope).Collect(name.CStr()).Count() == 1)
                    return true;
            }
            return false;
        }
        actual = FunctionLookup(source, scope).ResolveType(actual);
        Text raw;
        for (const auto& token : tokens)
            raw.Append(token.text);
        TypeInfo literalType;
        const bool literal = AssemblyValidator::TryLiteralType(raw, literalType);
        if (!Compatible(source, scope, type, actual, literal))
            return Fail(type, actual, error);
        return !literal || LiteralRange(source, scope, type, literalType, raw, error);
    }
    static bool Check(
        const Source& source, const IContainer& owner, const VariableDeclaration& field, bool dependent, Text& error)
    {
        if (!field.HasDefault || !field.Default)
            return true;
        if (field.Type == VariableDeclaration::Kind::EnumValue)
            return true; // Underlying enum checks are separate.
        if (field.Type == VariableDeclaration::Kind::Local && !field.Default->IsArray && !field.Default->IsGroup)
            return true; // Scalar local binding uses its exact execution-scope environment.
        if (field.Construct)
            return ValueType(source, &owner, field.Construct->BufferType, field.Construct->Initializer.Get(), error);
        if (dependent && (field.DeclaredType.Template || field.DeclaredType.Type == TypeInfo::Kind::Unresolved))
            return true;
        return ValueType(source, &owner, field.DeclaredType, field.Default.Get(), error);
    }
};
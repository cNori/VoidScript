#pragma once

#include "VEUtils.h"
#include "Reflection/VE_TypeInfo.h"
#include "Text/Source.h"
#include <stdint.h>
#include <stdio.h>

/// <summary>
/// Shared type description for source declarations, IntelliSense and Void Assembly.
/// </summary>
/// <remarks>
/// Does not own declarations or assume a target's pointer size, alignment or aggregate layout.
/// </remarks>
struct TypeFormat;
struct TemplateUse;

struct TypeInfo
{
    using Kind = VE_TypeInfo::Kind;

    static constexpr size_t BuiltinCount = (size_t)Kind::__BuiltinCount + 2;
    Kind Type = Kind::Unresolved;
    // Built-ins use their canonical name; user types retain their qualified symbol spelling.
    VEUtils::String Name;
    // Exact shape spelling, such as [], [Count] or [X,Y]. Resolution/counts belong to compilation.
    VEUtils::String ArrayShape;
    // Immutable parsed/resolved format snapshot. Scalars and legacy one-dimensional named arrays need none.
    // Children hold ordinary TypeInfo values, without back-pointers to this tree.
    VEUtils::SharedObject<TypeFormat> Format;
    VEUtils::SharedObject<TemplateUse> Template;
    // Assigned by the symbol/type binder. No owning pointer back to a graph (which could form cycles).
    size_t SymbolId = 0;
    // Optional compiler-reflected native storage. Zero means no native layout.
    // These are binding metadata, never syntax or guessed struct packing.
    uint64_t NativeSymbol = 0;
    size_t NativeSize = 0, NativeAlignment = 0;
    bool IsLiteralType = false;          // Internal scalar literal marker; source spelling is const T.
    bool NativeRequiresLifetime = false; // Native object cannot be constructed/copied as raw VM bytes.

    static const char* BuiltinName(Kind kind) noexcept
    {
        switch (kind)
        {
        case Kind::Double:
            return "double";
        case Kind::Float:
            return "float";
        case Kind::Half:
            return "half";
        case Kind::SignedLong:
            return "long";
        case Kind::SignedInt:
            return "int";
        case Kind::SignedShort:
            return "short";
        case Kind::SignedByte:
            return "byte";
        case Kind::UnsignedLong:
            return "ulong";
        case Kind::UnsignedInt:
            return "uint";
        case Kind::UnsignedShort:
            return "ushort";
        case Kind::UnsignedByte:
            return "ubyte";
        case Kind::CharByte:
            return "char";
        case Kind::CharShort:
            return "char16";
        case Kind::Boolean:
            return "bool";
        case Kind::Bit:
            return "bit";
        case Kind::Event:
            return "Event";
        case Kind::Pointer:
            return "pointer";
        case Kind::Wildcard:
            return "Wildcard";
        default:
            return nullptr;
        }
    }

    static bool TryBuiltin(const char* name, TypeInfo& output)
    {
        if (!name)
            return false;
        if (!strcmp(name, "bit"))
        {
            output.Type = Kind::Bit;
            output.Name.Assign(name);
            return true;
        }
        if (!strcmp(name, "Event"))
        {
            output.Type = Kind::Event;
            output.Name.Assign(name);
            return true;
        }
        if (!strncmp(name, "const ", 6))
        {
            TypeInfo literal;
            if (!TryBuiltin(name + 6, literal) || (!literal.IsCoreValue() && literal.Type != Kind::Boolean && literal.Type != Kind::Pointer && literal.Type != Kind::Bit))
                return false;
            literal.IsLiteralType = true;
            output = static_cast<TypeInfo&&>(literal);
            return true;
        }
        if (!strcmp(name, "char8"))
            name = "char";
        if (!strcmp(name, "wildcard"))
            name = "Wildcard";
        for (size_t i = static_cast<size_t>(Kind::Double); i <= static_cast<size_t>(Kind::Wildcard); ++i)
        {
            const auto kind = static_cast<Kind>(i);
            const char* builtin = BuiltinName(kind);
            if (builtin && strcmp(name, builtin) == 0)
            {
                TypeInfo result;
                result.Type = kind;
                result.Name.Assign(name);
                output = static_cast<TypeInfo&&>(result);
                return true;
            }
        }
        return false;
    }

    static bool TryCategory(const char* name, TypeInfo& output)
    {
        if (!name)
            return false;
        if (!strcmp(name, "Event"))
        {
            output.Type = Kind::Event;
            output.Name.Assign(name);
            return true;
        }
        Kind kind;
        if (!strcmp(name, "graph"))
            kind = Kind::Graph;
        else if (!strcmp(name, "interface"))
            kind = Kind::Interface;
        else if (!strcmp(name, "struct"))
            kind = Kind::Struct;
        else if (!strcmp(name, "enum"))
            kind = Kind::Enum;
        else
            return false;
        output.Type = kind;
        output.Name.Assign(name);
        return true;
    }
    bool IsGenericCategory() const noexcept
    {
        return (Type == Kind::Graph && Name.Equals(VEUtils::String("graph"))) ||
               (Type == Kind::Interface && Name.Equals(VEUtils::String("interface"))) ||
               (Type == Kind::Struct && Name.Equals(VEUtils::String("struct"))) ||
               (Type == Kind::Enum && Name.Equals(VEUtils::String("enum")));
    }
    bool AcceptsCategory(const TypeInfo& actual) const noexcept
    {
        return IsGenericCategory() && Type == actual.Type && ArrayShape.Equals(actual.ArrayShape);
    }

    // Unknown names stay symbolic; recognition here is not semantic type binding.
    static TypeInfo FromName(const char* name)
    {
        TypeInfo result;
        if (!TryBuiltin(name, result) && !TryCategory(name, result))
            result.Name.Assign(name);
        return result;
    }

    static bool GetBuiltin(size_t index, TypeInfo& output)
    {
        if (index >= BuiltinCount)
            return false;
        for (size_t i = static_cast<size_t>(Kind::Double); i <= static_cast<size_t>(Kind::Wildcard); ++i)
        {
            const char* name = BuiltinName(static_cast<Kind>(i));
            if (name && index-- == 0)
                return TryBuiltin(name, output);
        }
        return TryBuiltin(index == 0 ? "Event" : "bit", output);
    }

    static bool TryUserDefined(Kind kind, const char* qualifiedName, size_t symbolId, TypeInfo& output)
    {
        if (kind < Kind::Graph || kind > Kind::Struct || !qualifiedName || !*qualifiedName)
            return false;
        TypeInfo result;
        result.Type = kind;
        result.Name.Assign(qualifiedName);
        result.SymbolId = symbolId;
        output = static_cast<TypeInfo&&>(result);
        return true;
    }

    bool IsBuiltin() const noexcept
    {
        return (Type >= Kind::Double && Type <= Kind::Wildcard) || Type == Kind::Event || Type == Kind::Bit;
    }
    bool IsUserDefined() const noexcept
    {
        return Type >= Kind::Graph && Type <= Kind::Struct;
    }
    bool IsArray() const noexcept
    {
        return Type != Kind::Bit && !ArrayShape.IsEmpty();
    }
    size_t PackedBitCount() const noexcept
    {
        if (Type != Kind::Bit)
            return 0;
        if (ArrayShape.IsEmpty())
            return 1;
        size_t count = 0;
        if (ArrayShape.Length() < 3 || ArrayShape[0] != '[' || ArrayShape[ArrayShape.Length() - 1] != ']')
            return 0;
        for (size_t n = 1; n + 1 < ArrayShape.Length(); ++n)
        {
            const char ch = ArrayShape[n];
            if (ch < '0' || ch > '9' || count > (SIZE_MAX - size_t(ch - '0')) / 10)
                return 0;
            count = count * 10 + size_t(ch - '0');
        }
        return count;
    }
    bool IsPackedBitArray() const noexcept
    {
        return Type == Kind::Bit && !ArrayShape.IsEmpty();
    }
    Kind PackedBitCarrier() const noexcept
    {
        const size_t count = PackedBitCount();
        if (!count || count > 64)
            return Kind::Unresolved;
        if (count <= 8)
            return Kind::UnsignedByte;
        if (count <= 16)
            return Kind::UnsignedShort;
        return count <= 32 ? Kind::UnsignedInt : Kind::UnsignedLong;
    }
    bool IsFloatingPoint() const noexcept
    {
        return !IsArray() && Type >= Kind::Double && Type <= Kind::Half;
    }
    bool IsSignedInteger() const noexcept
    {
        return !IsArray() && Type >= Kind::SignedLong && Type <= Kind::SignedByte;
    }
    bool IsUnsignedInteger() const noexcept
    {
        return !IsArray() && ((Type >= Kind::UnsignedLong && Type <= Kind::UnsignedByte) ||
                              (Type == Kind::Bit && PackedBitCarrier() != Kind::Unresolved));
    }
    bool IsInteger() const noexcept
    {
        return IsSignedInteger() || IsUnsignedInteger();
    }
    bool IsNumeric() const noexcept
    {
        return IsInteger() || IsFloatingPoint();
    }
    bool IsCharacter() const noexcept
    {
        return !IsArray() && (Type == Kind::CharByte || Type == Kind::CharShort);
    }
    // Concrete fixed-size scalar values. Wildcards, arrays and user-defined
    // containers are not eligible as an enum's underlying core value type.
    bool IsCoreValue() const noexcept
    {
        return Type != Kind::Bit && (IsNumeric() || IsCharacter());
    }
    bool IsWildcard() const noexcept
    {
        return Type == Kind::Wildcard;
    }
    bool IsCharacterArray() const noexcept
    {
        return IsArray() && (Type == Kind::CharByte || Type == Kind::CharShort);
    }

    // Scalar width only. Zero means no fixed scalar width; it never means an empty object layout.
    unsigned int BitWidth() const noexcept
    {
        if (IsArray())
            return 0;
        switch (Type)
        {
        case Kind::Bit:
            return PackedBitCarrier() == Kind::Unresolved ? 0 : unsigned(PackedBitCount());
        case Kind::Double:
        case Kind::SignedLong:
        case Kind::UnsignedLong:
            return 64;
        case Kind::Float:
        case Kind::SignedInt:
        case Kind::UnsignedInt:
            return 32;
        case Kind::Half:
        case Kind::SignedShort:
        case Kind::UnsignedShort:
        case Kind::CharShort:
            return 16;
        case Kind::SignedByte:
        case Kind::UnsignedByte:
        case Kind::CharByte:
        case Kind::Boolean:
            return 8;
        default:
            return 0;
        }
    }
};

// Type/value arguments remain source metadata until a template is specialized.
struct TemplateUse
{
    using Text = decltype(TypeInfo().Name);
    struct Argument
    {
        TypeInfo Type;
        Text Value;
        bool IsType = true;
    };
    Text Name;
    VEUtils::Array<Argument> Arguments;
};

// A source-backed, compositional format tree. Indices survive array growth;
// synthetic groups never become editable declarations in the source file.
struct TypeFormat
{
    using Text = decltype(TypeInfo().Name);
    using Tokens = VEUtils::Array<Tokenizer::Token>;
    enum class Kind
    {
        Named,
        Array,
        Group
    };
    struct Extent
    {
        Text Spelling;
        uint64_t Value = 0;
        bool IsParameter = false;
        size_t FirstToken = 0, EndToken = 0;
    };
    struct Member
    {
        Text Name;
        size_t Ordinal = 0, Type = 0, FirstToken = 0, EndToken = 0;
        bool HasName = false;
        VEUtils::Array<Source::AttributeSection> Attributes;
    };
    struct Node
    {
        Kind Form = Kind::Named;
        Text SourceName, Key;
        TypeInfo Type; // Resolved node type; Format is always empty here.
        bool ReadOnly = false;
        bool IsArrayElementWrapper = false; // Syntax [{...} Name]; one real named group member.
        size_t FirstToken = 0, EndToken = 0, Element = SIZE_MAX;
        VEUtils::Array<Extent> Dimensions;
        VEUtils::Array<Member> Members;
        VEUtils::Array<Source::AttributeSection> Attributes;
    };
    Tokens SourceTokens;
    Text SourceText;
    VEUtils::Array<Node> Nodes;
    size_t Root = 0;
    bool TypesResolved = false, ContextIndependent = false, HasRuntimeWildcard = false;

    static Text Index(size_t value)
    {
        char text[32];
        snprintf(text, sizeof(text), "%llu", static_cast<unsigned long long>(value));
        return Text(text);
    }
    static Text SyntheticName(const Text& key)
    {
        uint64_t hash = UINT64_C(14695981039346656037);
        for (size_t n = 0; n < key.Length(); ++n)
        {
            hash ^= static_cast<unsigned char>(key[n]);
            hash *= UINT64_C(1099511628211);
        }
        char name[48];
        snprintf(name, sizeof(name), "__vs_group_%016llx", static_cast<unsigned long long>(hash));
        return Text(name);
    }
    Text Shape(const Node& node) const
    {
        Text shape("[");
        for (size_t n = 0; n < node.Dimensions.Count(); ++n)
        {
            if (n)
                shape.Append(",");
            shape.Append(node.Dimensions[n].Spelling);
        }
        shape.Append("]");
        return shape;
    }
    // Children are appended before their parent. Named Type values are supplied
    // by the parser or resolver; rebuilding never re-resolves names itself.
    void Rebuild()
    {
        HasRuntimeWildcard = false;
        TypesResolved = true;
        ContextIndependent = true;
        for (auto& node : Nodes)
        {
            Text key;
            if (node.ReadOnly)
                key.Append("const:");
            if (node.Form == Kind::Named)
            {
                key.Append(node.Type.IsLiteralType ? "literal:" : "type:");
                key.Append(node.Type.Name);
                if (node.Type.Type == TypeInfo::Kind::Bit)
                    key.Append(node.Type.ArrayShape);
                if (node.Type.Type == TypeInfo::Kind::Unresolved && !node.Type.Name.Equals(Text("exec")))
                    TypesResolved = false;
                if (!node.Type.IsBuiltin() && !node.Type.IsGenericCategory() && !node.Type.Name.Equals(Text("exec")) &&
                    !node.Type.SymbolId)
                    ContextIndependent = false;
                if (node.Type.IsWildcard())
                    HasRuntimeWildcard = true;
            }
            else if (node.Form == Kind::Group)
            {
                key.Append("group{");
                for (const auto& field : node.Members)
                {
                    key.Append(field.HasName ? "named:" : "ordinal:");
                    key.Append(field.HasName ? field.Name : Index(field.Ordinal));
                    key.Append("=");
                    key.Append(Nodes[field.Type].Key);
                    key.Append(";");
                }
                key.Append("}");
                node.Type = TypeInfo();
                node.Type.Type = TypeInfo::Kind::Struct;
                node.Type.Name = SyntheticName(key);
            }
            else
            {
                key.Append("array(");
                key.Append(Nodes[node.Element].Key);
                key.Append(")");
                key.Append(Shape(node));
                node.Type = Nodes[node.Element].Type;
                node.Type.Format.Reset();
                node.Type.ArrayShape = Shape(node);
            }
            node.Key = static_cast<Text&&>(key);
        }
    }
    bool ValidateNaming(Text& error) const
    {
        for (const auto& node : Nodes)
            if (node.Form == Kind::Group)
            {
                for (size_t n = 0; n < node.Members.Count(); ++n)
                {
                    const auto& member = node.Members[n];
                    if (!member.HasName || member.Name.IsEmpty())
                    {
                        error = Text("Group member requires a name after its type.");
                        return false;
                    }
                    for (size_t old = 0; old < n; ++old)
                        if (node.Members[old].Name.Equals(member.Name))
                        {
                            error = Text("Duplicate group member name: ");
                            error.Append(member.Name);
                            return false;
                        }
                }
                if (node.IsArrayElementWrapper && (node.Members.Count() != 1 || node.Members[0].Type >= Nodes.Count() ||
                                                   Nodes[node.Members[0].Type].Form != Kind::Group))
                {
                    error = Text("Named array element wrapper must contain one named group field.");
                    return false;
                }
            }
        return true;
    }
    bool NeedsDescriptor(size_t index) const
    {
        const auto& node = Nodes[index];
        if (node.Form == Kind::Group)
            return true;
        if (node.Form != Kind::Array)
            return false;
        const auto& element = Nodes[node.Element];
        return element.Form != Kind::Named || node.Dimensions.Count() != 1 || element.Type.IsWildcard() ||
               !element.Type.IsBuiltin();
    }
    Text Spelling(size_t index, bool suppressConst = false) const
    {
        const auto& node = Nodes[index];
        Text result;
        if (node.ReadOnly && !suppressConst)
            result.Append("const ");
        if (node.Form == Kind::Named)
        {
            result.Append(node.SourceName.IsEmpty() ? node.Type.Name : node.SourceName);
            if (node.Type.Type == TypeInfo::Kind::Bit)
                result.Append(node.Type.ArrayShape);
            return result;
        }
        if (node.Form == Kind::Group)
        {
            result.Append("{");
            for (size_t n = 0; n < node.Members.Count(); ++n)
            {
                if (n)
                    result.Append(",");
                const auto& member = node.Members[n];
                for (const auto& section : member.Attributes)
                {
                    for (const auto& token : section.Tokens)
                        result.Append(token.text);
                    result.Append(" ");
                }
                result.Append(Spelling(member.Type));
                result.Append(" ");
                result.Append(member.Name);
            }
            result.Append("}");
            return result;
        }
        size_t element = node.Element;
        while (Nodes[element].Form == Kind::Array)
            element = Nodes[element].Element;
        result.Append(Spelling(element, node.ReadOnly));
        for (size_t array = index; Nodes[array].Form == Kind::Array; array = Nodes[array].Element)
            result.Append(Shape(Nodes[array]));
        return result;
    }
    TypeInfo SubType(size_t index) const
    {
        TypeInfo result = Nodes[index].Type;
        if (NeedsDescriptor(index))
        {
            auto tree = VEUtils::SharedObject<TypeFormat>(new TypeFormat(*this));
            tree->Root = index;
            // Subtypes can be synthesized wrappers without standalone source
            // tokens. Supply a valid structural spelling for editor builders.
            tree->SourceText = Spelling(index);
            result.Format = tree;
        }
        return result;
    }
    bool FixedCount(size_t index, size_t& count) const
    {
        const auto& node = Nodes[index];
        count = 0;
        if (node.Form != Kind::Array)
            return false;
        if (!node.Dimensions.Count())
            return true;
        count = 1;
        for (const auto& extent : node.Dimensions)
        {
            if (extent.IsParameter || !extent.Value || extent.Value > SIZE_MAX / count)
                return false;
            count *= size_t(extent.Value);
        }
        return true;
    }
    bool HasGroups() const
    {
        for (const auto& node : Nodes)
            if (node.Form == Kind::Group)
                return true;
        return false;
    }
};

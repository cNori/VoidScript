#pragma once
#include <stddef.h>
#include <stdint.h>

// Immutable runtime mirror of resolved VoidScript types. Descriptors borrow
// module-owned/static storage; they never own editor anchors or compiler strings.
struct VE_TypeInfo;
struct VE_NativeReceiver
{
    const VE_TypeInfo* Type = nullptr;
    void* Data = nullptr;
};
struct VE_VTable;
struct VE_TypeInfo
{
    enum class Kind
    {
        Unresolved,
        Double,
        Float,
        Half,
        SignedLong,
        SignedInt,
        SignedShort,
        SignedByte,
        UnsignedLong,
        UnsignedInt,
        UnsignedShort,
        UnsignedByte,
        CharByte,
        CharShort,
        Boolean,
        Pointer,
        __BuiltinCount,
        Wildcard,
        Graph,
        Interface,
        Enum,
        Struct,
        Array,
        Group,
        Library,
        Exec,
        Event,
        Bit
    };
    enum class Access : uint8_t
    {
        Default,
        Public,
        Private,
        Protected,
        Internal
    };
    enum class Direction : uint8_t
    {
        None,
        In,
        Out
    };
    enum class Execution : uint8_t
    {
        Pure,
        Implicit,
        Explicit
    };
    enum class NodeKind : uint8_t
    {
        Node,
        Assembly,
        Macro,
        Event
    };
    enum Qualifier : uint32_t
    {
        Const = 1,
        Reference = 2,
        CompilerLiteral = 4
    };
    enum Flag : uint32_t
    {
        LayoutKnown = 1,
        PayloadLayoutKnown = 2,
        Managed = 4,
        Exported = 8,
        Union = 16
    };
    template <class T> struct View
    {
        const T* Data = nullptr;
        size_t Count = 0;
        const T* begin() const
        {
            return Data;
        }
        const T* end() const
        {
            return Count ? Data + Count : Data;
        }
        const T& operator[](size_t index) const
        {
            return Data[index];
        }
    };
    struct Attribute;
    struct TypeReference;
    struct Field;
    struct Parameter;
    struct Node;
    struct Dimension;

    uint64_t Id = 0;
    const char* Name = nullptr;
    Kind Type = Kind::Unresolved;
    uint32_t Flags = 0;
    // Size describes a variable of this type. Graph payload is a separate layout.
    size_t Size = 0, Alignment = 0, PayloadSize = 0, PayloadAlignment = 0;
    const VE_TypeInfo* Element = nullptr;
    View<Dimension> Dimensions;
    View<Field> Fields;
    View<Node> Nodes;
    // Semantic extensions; do not infer native inheritance offsets from these.
    View<TypeReference> Extensions;
    View<Attribute> Attributes;
    const VE_VTable* VTable = nullptr; // Event slots only; structs have no vtable.

    static constexpr uint64_t Hash(const char* text)
    {
        uint64_t value = UINT64_C(14695981039346656037);
        if (text)
            for (; *text; ++text)
            {
                value ^= static_cast<unsigned char>(*text);
                value *= UINT64_C(1099511628211);
            }
        return value;
    }
    static bool Equal(const char* a, const char* b)
    {
        if (!a || !b)
            return a == b;
        while (*a && *a == *b)
        {
            ++a;
            ++b;
        }
        return *a == *b;
    }
    const Field* FindField(const char* name) const;
    const Node* FindNode(const char* name, size_t overload = 0) const;
};
struct VE_TypeInfo::Attribute
{
    const char* Name = nullptr;
    const char* Target = nullptr;
    const char* Arguments = nullptr; // Preserved token text; host decides meaning.
    bool HasArgumentList = false;
};
struct VE_TypeInfo::TypeReference
{
    const VE_TypeInfo* Type = nullptr;
    uint32_t Qualifiers = 0;
};
struct VE_TypeInfo::Field
{
    const char* Name = nullptr;
    TypeReference Value;
    Access Accessibility = Access::Default;
    size_t Offset = 0;
    bool HasOffset = false; // Library globals and semantic-only members have no instance offset.
    const char* DefaultValue = nullptr;
    View<Attribute> Attributes;
    int64_t OffsetBits = -1;
    size_t BitWidth = 0;
};
struct VE_TypeInfo::Parameter
{
    const char* Name = nullptr;
    TypeReference Value;
    Direction Flow = Direction::None;
    const char* DefaultValue = nullptr;
    View<Attribute> Attributes;
};
struct VE_TypeInfo::Node
{
    const char* Name = nullptr;
    const char* Signature = nullptr;
    NodeKind Kind = NodeKind::Node;
    Execution Flow = Execution::Implicit;
    Access Accessibility = Access::Default;
    bool Async = false;
    View<Parameter> Parameters;
    View<Attribute> Attributes;
    // Address of an exact typed C++ function-pointer object, not a function->void* cast.
    // Null when no native body is emitted (for example an event declaration).
    const void* NativeHandle = nullptr;
    size_t NativeHandleSize = 0;
    bool InstanceMethod = false;
    bool (*NativeInvoke)(void*, void* const*, size_t) = nullptr;
    const VE_TypeInfo* NativeReceiverType = nullptr;
};
struct VE_TypeInfo::Dimension
{
    uint64_t Count = 0;
    const char* Capture = nullptr; // Null for a concrete extent; [] has an empty dimension view.
};
inline const VE_TypeInfo::Field* VE_TypeInfo::FindField(const char* name) const
{
    for (const auto& field : Fields)
        if (Equal(field.Name, name))
            return &field;
    return nullptr;
}
inline const VE_TypeInfo::Node* VE_TypeInfo::FindNode(const char* name, size_t overload) const
{
    for (const auto& node : Nodes)
        if (Equal(node.Name, name))
        {
            if (!overload--)
                return &node;
        }
    return nullptr;
}
struct VE_TypeInfoModule
{
    VE_TypeInfo::View<const VE_TypeInfo*> Types;
    const VE_TypeInfo* Find(const char* name) const
    {
        for (const auto* type : Types)
            if (type && type->Type != VE_TypeInfo::Kind::Library && VE_TypeInfo::Equal(type->Name, name))
                return type;
        return nullptr;
    }
    const VE_TypeInfo* FindScope(const char* name) const
    {
        for (const auto* type : Types)
            if (type && type->Type == VE_TypeInfo::Kind::Library && VE_TypeInfo::Equal(type->Name, name))
                return type;
        return nullptr;
    }
    const VE_TypeInfo* Find(uint64_t id) const
    {
        for (const auto* type : Types)
            if (type && type->Id == id)
                return type;
        return nullptr;
    }
};

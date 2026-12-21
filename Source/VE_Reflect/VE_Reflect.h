#pragma once
#include <stddef.h>
#include <stdint.h>

#ifndef VE_REFLECT_API
#define VE_REFLECT_API
#endif

namespace VE_Reflect
{
    using Id = uint64_t;
    template <class T> struct View
    {
        const T* Data;
        size_t Count;
        const T* begin() const
        {
            return Data;
        }
        const T* end() const
        {
            return Count ? Data + Count : Data;
        }
        const T& operator[](size_t i) const
        {
            return Data[i];
        }
    };
    enum class Kind : uint8_t
    {
        Unknown,
        Void,
        Boolean,
        Signed,
        Unsigned,
        Float,
        Record,
        Enum,
        Pointer,
        MemberPointer,
        LValueReference,
        RValueReference,
        Array,
        Function,
        Alias,
        Namespace
    };
    enum class Access : uint8_t
    {
        None,
        Public,
        Protected,
        Private
    };
    enum Qualifier : uint32_t
    {
        Const = 1,
        Volatile = 2,
        Restrict = 4
    };
    enum Flag : uint32_t
    {
        Static = 1,
        Virtual = 2,
        PureVirtual = 4,
        ConstMethod = 8,
        VolatileMethod = 16,
        Variadic = 32,
        Deleted = 64,
        Noexcept = 128,
        BitField = 256,
        Mutable = 512,
        ScopedEnum = 1024,
        Abstract = 2048,
        Incomplete = 4096,
        Internal = 8192,
        TrivialStorage = 16384,
        DefaultConstructor = 32768,
        CopyConstructor = 65536,
        MoveConstructor = 131072,
        ConvertingConstructor = 262144,
        Defaulted = 524288,
        DefaultConstructible = 1048576,
        CopyConstructible = 2097152,
        MoveConstructible = 4194304,
        Destructible = 8388608,
        Implicit = 16777216,
        DelegateBinding = 33554432,
        StaticValueGetter = 67108864,
        DelegateEvent = 134217728
    };
    enum class FunctionKind : uint8_t
    {
        Free,
        Method,
        Constructor,
        Destructor,
        Conversion
    };
    struct Layer
    {
        Kind Type;
        uint32_t Qualifiers;
        int64_t Count;
    };
    struct TypeRef
    {
        const char* Spelling;
        const char* Canonical;
        int64_t Size;
        int64_t Alignment;
        View<Layer> Layers; // Outermost pointer/reference/array through base type.
    };
    struct Location
    {
        const char* File;
        uint32_t Line, Column;
    };
    using InvokeFn = void (*)(void* object, void* const* arguments, void* result);
    using ConstructFn = void* (*)(void* const* arguments);
    using DeleteFn = void (*)(void* object);
    using DeletedFn = void (*)(void* context);
    using ObserveFn = void* (*)(void* object, void* context, DeletedFn deleted);
    using UnobserveFn = void (*)(void* token);
    using ConstAddressFn = const void* (*)(const void*);
    using AddressFn = void* (*)(void*);
    using ReadFn = void (*)(const void*, void*);
    using WriteFn = void (*)(void*, const void*);
    struct Parameter
    {
        const char* Name;
        TypeRef Type;
        const char* Default;
    };
    struct Function
    {
        Id Symbol;
        const char* Name;
        const char* QualifiedName;
        const char* Signature;  // Exact overload lookup key, includes cv/ref qualifiers.
        const char* NativeType; // Compiler spelling, including exception specifications.
        const char* Owner;
        FunctionKind Kind;
        Access Accessibility;
        uint32_t Flags;
        uint32_t CallingConvention;
        uint32_t RefQualifier;
        TypeRef Result;
        View<Parameter> Parameters;
        size_t ResultStorageSize, ResultStorageAlignment;
        InvokeFn Invoke;          // Raw, unchecked native ABI bridge; no allocation/boxing.
        const void* NativeHandle; // Address of the EXACT typed pointer object, not a void* cast of a member pointer.
        size_t NativeHandleSize;
        const char* UnavailableReason;
        Location Source;
        const char* CppNamespace;        // Compiler semantic namespace; "" is explicitly global.
        ConstructFn Construct = nullptr; // Native new-expression, including class allocation policy.
    };
    struct Field
    {
        Id Symbol;
        const char* Name;
        const char* QualifiedName;
        TypeRef Type;
        Access Accessibility;
        uint32_t Flags;
        int64_t OffsetBits; // Compiler layout; -1 for static/unavailable.
        int32_t BitWidth;   // -1 when not a bit field.
        ConstAddressFn Address;
        AddressFn MutableAddress;
        ReadFn Read; // Scalar bit fields only; normal fields use their native address.
        WriteFn Write;
        Location Source;
    };
    struct Base
    {
        const char* Name;
        Access Accessibility;
        bool Virtual;
        int64_t OffsetBits;  // -1 for virtual/dynamic or unsupported layouts.
        ConstAddressFn Cast; // Compiler performs real MI/virtual-base adjustment.
        AddressFn MutableCast;
    };
    struct EnumValue
    {
        const char* Name;
        uint64_t Bits;
        Location Source;
    };
    // Native blobs are only VM-owned when copying and destroying their bytes is safe.
    template <class T> struct TrivialNativeStorage
    {
        static constexpr bool Value = __is_trivially_copyable(T) && __has_trivial_destructor(T);
    };
    struct Type
    {
        Id Symbol;
        const char* Name;
        const char* Declaration; // Compiler record/alias/enum kind; namespaces are scopes.
        Kind Category;
        uint32_t Flags;
        int64_t Size, Alignment; // Negative means the compiler could not provide layout.
        TypeRef Underlying;
        View<Field> Fields;
        View<Base> Bases;
        View<EnumValue> Values;
        View<const Function*> Functions;
        Location Source;
        DeleteFn Delete = nullptr; // Matching native deletion policy; no allocator guessing.
        ObserveFn Observe = nullptr;
        UnobserveFn Unobserve = nullptr;
    };
    struct Module
    {
        const char* Name;
        const char* Compiler;
        const char* Target;
        const char* Fingerprint;
        View<Type> Types;
        View<Function> Functions;
        View<Type> Scopes; // Module-owned namespace/global-variable views, not unique types.
    };
    VE_REFLECT_API Id Hash(const char* domain, const char* name);
    VE_REFLECT_API const Field* FindField(const Type& type, const char* name);
    VE_REFLECT_API const EnumValue* FindValue(const Type& type, const char* name);

    // Registration is explicit, transactional, and done before concurrent readers.
    // Descriptors are borrowed and must outlive the registry; generated modules are static.
    class VE_REFLECT_API Registry
    {
        struct Entry
        {
            Id Key;
            const char* Name;
            const void* Value;
            bool IsFunction;
        };
        Entry* _entries = nullptr;
        size_t _capacity = 0, _count = 0;

    public:
        Registry() = default;
        ~Registry();
        Registry(const Registry&) = delete;
        Registry& operator=(const Registry&) = delete;
        bool Register(const Module& module);
        const Type* FindType(const char* qualifiedName) const;
        const Function* FindFunction(const char* signature) const;
        size_t Count() const
        {
            return _count;
        }
    };
    // No std::addressof dependency and no overloaded operator& invocation.
    template <class T> T* AddressOf(T& value)
    {
        return reinterpret_cast<T*>(&const_cast<char&>(reinterpret_cast<const volatile char&>(value)));
    }
    template <class T> struct RemoveReference
    {
        using Type = T;
    };
    template <class T> struct RemoveReference<T&>
    {
        using Type = T;
    };
    template <class T> struct RemoveReference<T&&>
    {
        using Type = T;
    };
} // namespace VE_Reflect

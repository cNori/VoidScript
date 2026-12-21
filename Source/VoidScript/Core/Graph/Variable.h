#pragma once
#include "../VEUtils.h"
#include "../Text/Source.h"
#include "../TypeInfo.h"

/// <summary>Shared source-backed declaration for members, parameters, locals and enum values.</summary>
class VariableDeclaration : public Source::IAnchor
{
public:
    enum class Kind
    {
        Field,
        Parameter,
        Local,
        EnumValue,
        Property
    };
    enum class Direction
    {
        None,
        In,
        Out
    };
    enum class Access
    {
        Default,
        Public,
        Private,
        Protected,
        Internal
    };
    enum class TypeBinding
    {
        Unresolved,
        Concrete,
        CompileTimeWildcard,
        RuntimeWildcard
    };

    struct Value
    {
        VEUtils::Array<Source::AttributeSection> Attributes;
        VEUtils::Array<Tokenizer::Token> Tokens;
        bool IsArray = false;
        bool IsGroup = false;
        VEUtils::Array<VEUtils::SharedObject<Value>> Elements;
    };

    struct Construction
    {
        TypeInfo BufferType;
        VEUtils::SharedObject<Value> Initializer;
        VEUtils::String ConstructorName;
    };
    VEUtils::SharedObject<Construction> Construct;
    size_t UnionGroup = 0; // Anonymous field storage group; zero means ordinary storage.
    Kind Type = Kind::Field;
    Direction Flow = Direction::None;
    Access Accessibility = Access::Default;
    bool HasExplicitAccessibility = false;
    // Assigned by compilation/type resolution, never guessed from a type's spelling by the parser.
    TypeBinding Binding = TypeBinding::Unresolved;
    // Compiler-derived native field metadata; not serialized into editable source.
    bool HasNativeField = false, NativeFieldAccessible = false, NativeFieldStatic = false, NativeFieldBit = false;
    int64_t NativeFieldOffsetBits = -1;
    int32_t NativeFieldBitWidth = -1;
    TypeInfo DeclaredType;
    VEUtils::String Name;
    VEUtils::Array<Source::AttributeSection> Attributes;
    VEUtils::Array<Tokenizer::Token> DocumentationComments;
    VEUtils::Array<Tokenizer::Token> TypeTokens;
    VEUtils::Array<Tokenizer::Token> ArrayShape;
    bool IsConst = false;
    bool IsReference = false;
    bool InheritedType = false;
    bool HasDefault = false;
    // Source order, not an implicitly generated numeric value.
    size_t Ordinal = 0;
    VEUtils::SharedObject<Value> Default;
};

struct Variable
{
};

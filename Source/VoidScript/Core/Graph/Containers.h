#pragma once
#include "../VEUtils.h"
#include "../../Core/Text/Source.h"
#include "../ASM/Instructions.h"
#include "../ASM/Variable.h"
#include "Variable.h"
#include "NodeInstance.h"

class PropertyDeclaration;

class IContainer : public Source::IAnchor
{
public:
    enum class ContainerKind
    {
        Node,
        Assembly,
        Macro,
        Event,
        Graph,
        Interface,
        Struct,
        Enum,
        Library,
        Blueprint,
        Tag
    };
    ~IContainer() override = default;
    VEUtils::String Name;
    TypeInfo TypeAliasTarget; // Empty, single-base blueprints are transparent type aliases.
    struct TemplateParameter
    {
        VEUtils::String Name;
        TypeInfo Type;
        bool IsType = true, IsPack = false, IsConst = false;
    };
    VEUtils::Array<TemplateParameter> TemplateParameters;
    bool IsClosedTemplateInstance = false;
    bool RuntimeTemplateFallback = false, CompilerArrayConstructor = false;
    const IContainer* TemplateDefinition = nullptr;
    VEUtils::SharedObject<TemplateUse> ClosedTemplate;
    VEUtils::String SpecializationName; // Semantic spelling, separate from the emitted C++ symbol.
    bool IsSyntheticFormat = false;     // Compiler declaration for a structural value type and its lifecycle nodes.
    struct BlueprintMember
    {
        VEUtils::String Name, Prefix, Suffix;
    };
    VEUtils::Array<BlueprintMember> BlueprintMembers; // Source names mapped to explicit generated members.
    VEUtils::String LiteralBaseField;                 // Make seeds this inlined blueprint base field.
    TypeInfo CompilerLiteralExtension;                // Preserve the compile-time extension during specialization.
    enum class ValueOperation
    {
        None,
        Copy,
        Destroy,
        SizeOf,
        Equals,
        Make,
        Reflection
    };
    ValueOperation CompilerValueOperation = ValueOperation::None;
    TypeInfo CompilerValueType;
    VEUtils::Array<VEUtils::String> NativeBases; // Accessible C++ ancestors from compiler reflection.
    const void* NativeCatalogue = nullptr;       // Borrowed native registry; owned by Source::NativeResources.
    const void* NativeDescriptor = nullptr;      // Borrowed compiler-reflected VE_Reflect::Type.
    TypeInfo NativeLayout;                       // Populated only by native projection validation.
    // Lexical source scope. Kept separately from host-defined attributes.
    bool HasLexicalNamespace = false;
    VEUtils::String LexicalNamespace;
    VEUtils::Array<VEUtils::String> LexicalUsings;
    bool IsCompilerDefault = false; // Compilation-view metadata; never serialized into user source.
    using Access = VariableDeclaration::Access;
    Access Accessibility = Access::Default;
    bool HasExplicitAccessibility = false;
    VEUtils::Array<Source::AttributeSection> Attributes;
    VEUtils::Array<Tokenizer::Token> DocumentationComments;
    // Handles also appear as line placements, so editor ordering never depends on field array addresses.
    VEUtils::Array<Source::Anchor> Fields;
    VEUtils::Array<Source::Anchor> Declarations;
    VEUtils::Array<Source::Anchor> Properties;
    // Variables, properties and nested declarations in source order. All lists
    // reference the same objects as their source placements.
    VEUtils::Array<Source::Anchor> Members;
    PropertyDeclaration* GetProperty(size_t index) noexcept;
    const PropertyDeclaration* GetProperty(size_t index) const noexcept;
    VariableDeclaration* GetField(size_t index) noexcept
    {
        return index < Fields.Count() ? static_cast<VariableDeclaration*>(Fields[index].Get()) : nullptr;
    }
    const VariableDeclaration* GetField(size_t index) const noexcept
    {
        return index < Fields.Count() ? static_cast<const VariableDeclaration*>(Fields[index].Get()) : nullptr;
    }
    virtual ContainerKind GetKind() const noexcept = 0;
    bool TryGetTypeInfo(TypeInfo& output, size_t symbolId = 0) const
    {
        if (!TypeAliasTarget.Name.IsEmpty())
        {
            output = TypeInfo::FromName(Name.CStr());
            return true; // Lookup follows the alias in its lexical scope.
        }
        if (IsSyntheticFormat)
        {
            output = CompilerValueType;
            output.Name = Name;
            output.Type = TypeInfo::Kind::Struct;
            output.ArrayShape.Clear();
            output.IsLiteralType = false;
            output.SymbolId = symbolId;
            return true;
        }
        TypeInfo::Kind kind;
        switch (GetKind())
        {
        case ContainerKind::Graph:
            kind = TypeInfo::Kind::Graph;
            break;
        case ContainerKind::Interface:
            kind = TypeInfo::Kind::Interface;
            break;
        case ContainerKind::Enum:
            kind = TypeInfo::Kind::Enum;
            break;
        case ContainerKind::Struct:
            kind = TypeInfo::Kind::Struct;
            break;
        default:
            return false;
        }
        if (!TypeInfo::TryUserDefined(kind, Name.CStr(), symbolId, output))
            return false;
        output.NativeSymbol = NativeLayout.NativeSymbol;
        output.NativeSize = NativeLayout.NativeSize;
        output.NativeAlignment = NativeLayout.NativeAlignment;
        output.NativeRequiresLifetime = NativeLayout.NativeRequiresLifetime;
        return true;
    }
    // First pass parses attributes/name/header; individual body parsers follow later.
    virtual VOID_SCRIPT_CORE_API void Parshe();
    // Unedited containers already own their source lines. Later builders replace only dirty parts.
    virtual void Build() {}
    bool HasErrors() const noexcept
    {
        return _hasErrors;
    }

private:
    bool _hasErrors = false;
};

/// <summary>
/// function like can have local filed, input fields
/// </summary>
/// <seealso cref="IContainer" />
// Compile-time attribute definition. Fields are metadata parameters, not runtime pins.
class TagDeclaration : public IContainer
{
public:
    VEUtils::Array<VEUtils::String> AllowedTargets;
    ContainerKind GetKind() const noexcept override
    {
        return ContainerKind::Tag;
    }
    bool Allows(const char* target) const
    {
        for (const auto& item : AllowedTargets)
            if (item.Equals(VEUtils::String(target)))
                return true;
        return false;
    }
};

class NodeDeclaration : public IContainer
{
public:
    enum TypeKind
    {
        //normal function
        Node,
        //void assembly
        Assembly,
        //c++ macro
        Macro,
        //function pointer
        Event,
    };
#pragma region Shared
    TypeKind Type = Node;
    bool IsPure = false;
    bool HasUnboundBody = false; // Source statements not yet bound to Instances.
    enum class ExecutionKind
    {
        Pure,
        Implicit,
        Explicit
    };
    size_t GetExecPinCount(VariableDeclaration::Direction direction) const noexcept
    {
        size_t count = 0;
        for (size_t i = 0; i < Fields.Count(); ++i)
        {
            const auto* field = GetField(i);
            if (field && field->Type == VariableDeclaration::Kind::Parameter && field->Flow == direction &&
                strcmp(field->DeclaredType.Name.CStr(), "exec") == 0)
                ++count;
        }
        return count;
    }
    ExecutionKind GetExecutionKind() const noexcept
    {
        if (GetExecPinCount(VariableDeclaration::Direction::In) || GetExecPinCount(VariableDeclaration::Direction::Out))
            return ExecutionKind::Explicit;
        return IsPure ? ExecutionKind::Pure : ExecutionKind::Implicit;
    }
    bool HasValidExecutionPins() const noexcept
    {
        const auto inputs = GetExecPinCount(VariableDeclaration::Direction::In);
        const auto outputs = GetExecPinCount(VariableDeclaration::Direction::Out);
        return (!inputs && !outputs && (Type != Macro || IsPure)) || (inputs && outputs);
    }
    bool NeedsImplicitExecutionPins() const noexcept
    {
        return GetExecutionKind() == ExecutionKind::Implicit;
    }
    enum class AccessorKind
    {
        None,
        Get,
        Set
    };
    AccessorKind Accessor = AccessorKind::None;
    bool IsAutomaticAccessor = false;
    // Implicit value parameter supplied by the containing property.
    Source::Anchor AccessorValue;
    // A declaration pin is a parameter, not a connection or a copy of its metadata.
    // These handles share the parameter's source anchor with Fields and source lines.
    using Pin = VariableDeclaration;
    VEUtils::Array<Source::Anchor> Pins;
    VEUtils::Array<Source::Anchor> InputPins;
    VEUtils::Array<Source::Anchor> OutputPins;
    Pin* GetPin(size_t index) noexcept
    {
        return index < Pins.Count() ? static_cast<Pin*>(Pins[index].Get()) : nullptr;
    }
    const Pin* GetPin(size_t index) const noexcept
    {
        return index < Pins.Count() ? static_cast<const Pin*>(Pins[index].Get()) : nullptr;
    }
    Pin* GetInputPin(size_t index) noexcept
    {
        return index < InputPins.Count() ? static_cast<Pin*>(InputPins[index].Get()) : nullptr;
    }
    const Pin* GetInputPin(size_t index) const noexcept
    {
        return index < InputPins.Count() ? static_cast<const Pin*>(InputPins[index].Get()) : nullptr;
    }
    Pin* GetOutputPin(size_t index) noexcept
    {
        return index < OutputPins.Count() ? static_cast<Pin*>(OutputPins[index].Get()) : nullptr;
    }
    const Pin* GetOutputPin(size_t index) const noexcept
    {
        return index < OutputPins.Count() ? static_cast<const Pin*>(OutputPins[index].Get()) : nullptr;
    }
    // Call after manually adding/removing parameters or changing their direction.
    // Preserve declaration order, including exec pins; array pins retain their shape.
    void RefreshPins()
    {
        Pins.Clear();
        InputPins.Clear();
        OutputPins.Clear();
        for (size_t i = 0; i < Fields.Count(); ++i)
        {
            const auto* field = GetField(i);
            if (!field || field->Type != Pin::Kind::Parameter)
                continue;
            Pins.Add(Fields[i]);
            if (field->Flow == Pin::Direction::In)
                InputPins.Add(Fields[i]);
            else if (field->Flow == Pin::Direction::Out)
                OutputPins.Add(Fields[i]);
        }
    }
    void Parshe() override
    {
        Pins.Clear();
        InputPins.Clear();
        OutputPins.Clear();
        IContainer::Parshe();
        if (!HasErrors())
            RefreshPins();
    }
    // Rebuild the complete declaration into its owned source lines.
    VOID_SCRIPT_CORE_API void Build() override;
    ContainerKind GetKind() const noexcept override
    {
        switch (Type)
        {
        case Assembly:
            return ContainerKind::Assembly;
        case Macro:
            return ContainerKind::Macro;
        case Event:
            return ContainerKind::Event;
        default:
            return ContainerKind::Node;
        }
    }

    //...
#pragma endregion
#pragma region Node
    VEUtils::Array<VariableDeclaration> Locals;
    // Calls placed inside this declaration's body. Shared handles survive array growth.
    using Instance = VEUtils::SharedObject<NodeInstance>;
    VEUtils::Array<Instance> Instances;
    Instance AddInstance(NodeDeclaration& declaration)
    {
        Instance instance(new NodeInstance());
        instance->Bind(&declaration);
        Instances.Add(instance);
        return instance;
    }
#pragma endregion
#pragma region Assembly
    VEUtils::Array<AssemblyInstruction> AssemblyInstructions;
    VEUtils::Array<AssemblyVariable> AssemblyVariables;
#pragma endregion
};

// Shares the variable/type metadata, but owns get/set node declarations rather
// than a field initializer. Accessor bodies retain their original source layout.
class PropertyDeclaration : public VariableDeclaration
{
public:
    PropertyDeclaration()
    {
        Type = Kind::Property;
    }
    Source::Anchor Getter;
    Source::Anchor Setter;
    NodeDeclaration* GetGetter() noexcept
    {
        return static_cast<NodeDeclaration*>(Getter.Get());
    }
    const NodeDeclaration* GetGetter() const noexcept
    {
        return static_cast<const NodeDeclaration*>(Getter.Get());
    }
    NodeDeclaration* GetSetter() noexcept
    {
        return static_cast<NodeDeclaration*>(Setter.Get());
    }
    const NodeDeclaration* GetSetter() const noexcept
    {
        return static_cast<const NodeDeclaration*>(Setter.Get());
    }
    void Build()
    {
        if (Getter)
            GetGetter()->Build();
        if (Setter)
            GetSetter()->Build();
    }
};

inline PropertyDeclaration* IContainer::GetProperty(size_t index) noexcept
{
    return index < Properties.Count() ? static_cast<PropertyDeclaration*>(Properties[index].Get()) : nullptr;
}
inline const PropertyDeclaration* IContainer::GetProperty(size_t index) const noexcept
{
    return index < Properties.Count() ? static_cast<const PropertyDeclaration*>(Properties[index].Get()) : nullptr;
}

/// <summary>
/// functions, property's, fields
/// </summary>
/// <seealso cref="Source::IAnchor" />
class GraphDeclaration : public IContainer
{
public:
    VEUtils::Array<Source::Anchor> Variables;
    VEUtils::Array<Source::Anchor> Nodes;
    void Parshe() override
    {
        Variables.Clear();
        Nodes.Clear();
        IContainer::Parshe();
        Variables = Fields;
        for (const auto& declaration : Declarations)
            if (dynamic_cast<NodeDeclaration*>(declaration.Get()))
                Nodes.Add(declaration);
    }
    void Build() override
    {
        for (const auto& node : Nodes)
            if (node)
                static_cast<NodeDeclaration*>(node.Get())->Build();
        for (const auto& property : Properties)
            if (property)
                static_cast<PropertyDeclaration*>(property.Get())->Build();
    }
    ContainerKind GetKind() const noexcept override
    {
        return ContainerKind::Graph;
    }
};

/// <summary>
/// Event/function-pointer signatures and property accessor signatures. No storage.
/// </summary>
/// <seealso cref="Source::IAnchor" />
class GraphInterfaceDeclaration : public IContainer
{
public:
    VEUtils::Array<Source::Anchor> Events;
    NodeDeclaration* GetEvent(size_t index) noexcept
    {
        return index < Events.Count() ? static_cast<NodeDeclaration*>(Events[index].Get()) : nullptr;
    }
    const NodeDeclaration* GetEvent(size_t index) const noexcept
    {
        return index < Events.Count() ? static_cast<const NodeDeclaration*>(Events[index].Get()) : nullptr;
    }
    void Parshe() override
    {
        Events.Clear();
        IContainer::Parshe();
        for (const auto& declaration : Declarations)
            if (auto* node = dynamic_cast<NodeDeclaration*>(declaration.Get()))
                if (node->Type == NodeDeclaration::Event)
                    Events.Add(declaration);
    }
    void Build() override
    {
        for (const auto& event : Events)
            if (event)
                static_cast<NodeDeclaration*>(event.Get())->Build();
        for (const auto& property : Properties)
            if (property)
                static_cast<PropertyDeclaration*>(property.Get())->Build();
    }
    ContainerKind GetKind() const noexcept override
    {
        return ContainerKind::Interface;
    }
};

/// <summary>
/// Value storage with ordinary functions and properties; no virtual dispatch.
/// </summary>
/// <seealso cref="Source::IAnchor" />

class StructDeclaration : public IContainer
{
public:
    bool IsUnion = false;               // Contains anonymous union field groups; no active-member tag.
    VEUtils::Array<TypeInfo> BaseTypes; // Structural extension targets, resolved during lowering.
    bool HasLiteralBase = false;
    TypeInfo LiteralBase;
    // The compiler literal supplies storage; this declaration supplies its API.
    unsigned int LiteralBitWidth() const noexcept
    {
        return HasLiteralBase ? LiteralBase.BitWidth() : 0;
    }
    ContainerKind GetKind() const noexcept override
    {
        return ContainerKind::Struct;
    }
};

class EnumDeclaration : public IContainer
{
public:
    TypeInfo UnderlyingType = TypeInfo::FromName("int");
    ContainerKind GetKind() const noexcept override
    {
        return ContainerKind::Enum;
    }
};

class LibraryDeclaration : public IContainer
{
public:
    bool IsGlobal = false;
    VEUtils::Array<Source::Anchor> Functions;
    NodeDeclaration* GetFunction(size_t index) noexcept
    {
        return index < Functions.Count() ? static_cast<NodeDeclaration*>(Functions[index].Get()) : nullptr;
    }
    const NodeDeclaration* GetFunction(size_t index) const noexcept
    {
        return index < Functions.Count() ? static_cast<const NodeDeclaration*>(Functions[index].Get()) : nullptr;
    }
    void Parshe() override
    {
        Functions.Clear();
        IContainer::Parshe();
        for (const auto& declaration : Declarations)
            if (dynamic_cast<NodeDeclaration*>(declaration.Get()))
                Functions.Add(declaration);
    }
    void Build() override
    {
        for (const auto& function : Functions)
            if (function)
                static_cast<NodeDeclaration*>(function.Get())->Build();
    }
    ContainerKind GetKind() const noexcept override
    {
        return ContainerKind::Library;
    }
};

// A source generator. It has no runtime storage or shared-object identity.
class BlueprintDeclaration : public IContainer
{
public:
    ContainerKind GetKind() const noexcept override
    {
        return ContainerKind::Blueprint;
    }
};

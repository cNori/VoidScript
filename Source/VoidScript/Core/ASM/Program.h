#pragma once
#include "Instructions.h"
#include "../Text/Source.h"
#include "../Export.h"

class NodeDeclaration;
class VariableDeclaration;

struct AssemblyProgram
{
    using Text = VEUtils::String;
    using Indices = VEUtils::Array<size_t>;
    struct Origin
    {
        Text Node, Instance;
        size_t Line = 0; // One-based declaration-relative source line.
    };
    struct Slot
    {
        Text Name, SourceName;
        TypeInfo Type;
        bool IsInput = false, IsOutput = false, IsReference = false, IsReadOnly = false, IsAddressTaken = false;
        const VariableDeclaration* Declaration = nullptr;
    };
    struct Callee
    {
        Text Symbol, DisplayName;
        Text Owner;
        bool HasReceiver = false;
        bool IsPure = false;
        const NodeDeclaration* TargetDeclaration =
            nullptr; // Original callable identity; never replaced by signature specialization.
        const NodeDeclaration* Declaration =
            nullptr; // Concrete call-site signature, borrowed from source/generated metadata.
    };
    enum class StorageKind
    {
        Parameter,
        Local,
        InstanceField,
        LibraryField,
        Receiver,
        Register,
        Label,
        Callable,
        Literal,
        Unresolved
    };
    struct Parameter
    {
        Text Name;
        TypeInfo Type;
        bool IsOutput = false, IsReference = false, IsReadOnly = false;
        bool HasDefault = false;
        Text Default;
        VEUtils::Array<Source::AttributeSection> Attributes;
        const VariableDeclaration* Declaration = nullptr;
    };
    struct Field
    {
        Text Name, Owner;
        bool IsGlobal = false;          // Library fields are independent globals, not object members.
        bool IsImplicitLiteral = false; // Compiler-supplied scalar storage, with no source field.
        bool IsInherited = false;
        TypeInfo Type;
        bool IsReadOnly = false;
        const VariableDeclaration* Declaration = nullptr;
    };
    struct Operand
    {
        size_t Instruction = 0, Argument = 0, Index = 0;
        StorageKind Kind = StorageKind::Unresolved;
        const VariableDeclaration* Declaration = nullptr;
    };
    static Text GlobalName(const Text& owner, const Text& field)
    {
        Text result;
        for (size_t i = 0; i < owner.Length(); ++i)
        {
            const char ch = VEUtils::IsLetterOrDigit(owner[i]) || owner[i] == '_' ? owner[i] : '_';
            result.Append(&ch, 1);
        }
        result.Append("_");
        result.Append(field.CStr());
        return result;
    }
    // Typed function context survives body optimization. Source declarations are
    // borrowed and must outlive binding; indices refer to this program's tables.
    Text Owner, ReceiverType;
    VEUtils::Array<Parameter> Parameters;
    VEUtils::Array<Source::AttributeSection> Attributes;
    VEUtils::Array<Field> Fields;
    VEUtils::Array<Operand> Operands;
    VEUtils::Array<Source::Anchor> DeclarationOwners; // Generated type-specialized declarations.
    const NodeDeclaration* Declaration = nullptr;
    unsigned CompilerValueOperation = 0;
    TypeInfo CompilerValueType;
    bool CompilerValueManaged = false;
    bool IsExported = false;
    bool IsExternal = false;
    bool IsPure = false;
    bool HasImplicitEntry = false; // Default function entry needs no named label unless referenced.
    size_t PureInlines = 0;
    bool IsAsync = false;
    Text Target;            // Explicit cpu/gpu qualifier, when present in the declaration.
    Text SpecializationKey; // Compile-time array extent overload; never a runtime argument.
    struct Constant
    {
        Text Name;
        size_t Value = 0;
    };
    VEUtils::Array<Constant> Constants;
    struct RegisterValue
    {
        size_t Slot = 0, Register = 0;
    };
    VEUtils::Array<RegisterValue> RegisterValues; // Debug/type metadata, not ASM locals.
    Text Name;
    // Opaque identity of the already-bound receiver/instance context. Empty
    // means unbound, so receiver-dependent accessor calls cannot be inlined.
    Text Receiver;
    Text VersionKey; // Cached callable identity; never tokenize source on execution.
    bool IsDeferred = false, IsOptimized = false;
    const NodeDeclaration* SourceDeclaration = nullptr;
    VEUtils::Array<const NodeDeclaration*> SourceDependencies;
    VEUtils::Array<Slot> Slots;
    VEUtils::Array<AssemblyInstruction> Code;
    VEUtils::Array<Origin> Origins;
    VEUtils::Array<Text> Entries;
    // ExecOutputs identifies targets supplied by the caller. jump transfers
    // without returning; link inserts a body with an inline continuation.
    VEUtils::Array<Text> ExecOutputs;
    struct Callback
    {
        Text Symbol, Owner, Name, Receiver;
        const NodeDeclaration* Declaration = nullptr;
    };
    VEUtils::Array<Callback> Callbacks;
    VEUtils::Array<Callee> Callees;
    bool IsExecOutput(const Text& name) const noexcept
    {
        for (const auto& output : ExecOutputs)
            if (name.Equals(output) ||
                (name.Length() > output.Length() && memcmp(name.CStr(), output.CStr(), output.Length()) == 0 &&
                 name[output.Length()] == '['))
                return true;
        return false;
    }
    Text Generate() const
    {
        Text result;
        for (const auto& instruction : Code)
        {
            auto copy = instruction;
            if (copy.Kind != AssemblyInstruction::Label)
                result.Append("    ");
            const auto line = copy.Generate();
            result.Append(line.CStr(), line.Length());
            result.Append("\n");
        }
        return result;
    }
    // C-like typed function; Generate remains an explicit flat body dump.
    VOID_SCRIPT_CORE_API Text GenerateStructured(bool includeData = true) const;
};

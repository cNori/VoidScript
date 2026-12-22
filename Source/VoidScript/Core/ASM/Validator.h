#pragma once
#include "Program.h"

class IContainer;
// Resolving symbols/types and checking instruction contracts are separate from
// parsing text and from backend support. No new opcodes are introduced here.
class VOID_SCRIPT_CORE_API AssemblyValidator
{
public:
    using Text = AssemblyProgram::Text;
    using Parameter = AssemblyInstruction::Paramiter;
    struct CallParameter
    {
        TypeInfo Type;
        Parameter::FlowKind Flow = Parameter::Input;
        bool Reference = false, ReadOnly = false;
    };
    // Compiler/native binder supplies external symbols and exact signatures.
    // Name resolution must set Operand, DefincionType, TypeResolved and readonly
    // state, plus StorageDeclaration/CallableDeclaration when source-backed.
    using ResolveSymbol = bool (*)(void*, const Text&, Parameter&);
    using ResolveTypeInfo = bool (*)(void*, TypeInfo&);
    using ResolveSignature = bool (*)(void*, const Text&, size_t& count, size_t index, CallParameter&);
    struct Context
    {
        const Source* Symbols = nullptr;
        const IContainer* Owner = nullptr;
        const IContainer* Scope = nullptr; // Lexical declaration for namespace/using lookup.
        ResolveTypeInfo Types = nullptr;
        ResolveSymbol Symbol = nullptr;
        ResolveSignature Signature = nullptr;
        void* User = nullptr;
    };
    enum class Error
    {
        None,
        UnknownInstruction,
        ArgumentCount,
        InvalidSyntax,
        RegisterRange,
        UnknownSymbol,
        UnresolvedType,
        OperandKind,
        ReadOnly,
        ArrayTypeMismatch,
        CallSignature,
        CallArgumentCount,
        TypeMismatch,
        InvalidDiscard,
        DuplicateLabel
    };
    struct Diagnostic
    {
        Error Kind = Error::None;
        size_t Instruction = 0, Operand = 0, Element = 0;
        AssemblyProgram::Origin Source;
        Text Message;
    };
    struct Result
    {
        bool Success = false;
        bool RuntimeTypes = false;
        Diagnostic Failure;
    };
    // Canonical built-in literal inference, also used during node/pin generation.
    static bool TryLiteralType(const Text&, TypeInfo&);
    static bool TryEnumValue(const Parameter&, uint64_t& bits);
    // Transactional; failed resolution/validation leaves input metadata intact.
    static Result ResolveTypes(AssemblyProgram&, const Context&);
    static Result Resolve(AssemblyProgram&, const Context&);
    static Result Validate(const AssemblyProgram&, const Context&);
    // Final VASM has no implicit local storage. All temporary addresses must
    // already be lowered to registers or explicit memory operations.
    enum class Storage { Vasm, NativeCpp };
    static Result ValidateFinalStorage(const AssemblyProgram&);
    static Result ValidateFinalStorage(const AssemblyProgram&, Storage storage);
    static Result ResolveAndValidate(AssemblyProgram&, const Context&);
    static Result ResolveAndValidate(AssemblyProgram& program)
    {
        return ResolveAndValidate(program, Context{});
    }
};

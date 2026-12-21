#pragma once
#include "../VEUtils.h"
#include "../TypeInfo.h"
#include "MemoryRange.h"
#include "../Export.h"
class VariableDeclaration;
class NodeDeclaration;

struct AssemblyInstruction
{
public:
    enum TypeKind
    {
        // Arithmetic addition
        Add,
        // Arithmetic subtraction
        Subtract,
        // Arithmetic division Divide
        Divide,
        // Arithmetic multiplication Multiply
        Multiply,
        // Remainder / modulo
        Remainder,
        // Non-returning transfer: jump target / jump condition,target.
        Jump,
        // Selects from constant array or variadic arguments.
        // Type is inherited from the first element; all args must match.
        Select,
        // Load variable into register, may be optimized to move or discarded
        Load,
        // Store register into variable; may be optimized to move or discarded
        Store,
        // Move value; discarded if source and destination are the same register
        Move,
        // memcpy: copy source typed span into a destination typed span (source-first order).
        Copy,
        // memset: base address, typed range, repeated byte value.
        Fill,
        // Allocate Type[count] in the program heap; output is a pointer register.
        New,
        // Release an exact tracked allocation address; allocation size is runtime metadata.
        Free,
        // Convert one typed memory value at A to the typed destination at B.
        Cast,
        // Copy equal-sized source/destination typed memory values bit for bit.
        ReinterpretCast,
        // Minimum
        Min,
        // Maximum
        Max,
        // Nearest value: result, A, B (fixed VASM contract).
        Nearest,
        // Ceiling
        Ceil,
        // Floor
        Floor,
        // Truncate
        Truncate,
        // Absolute value
        Absolute,
        // Negation
        Negation,
        // Square root
        Sqrt,
        // Copy sign from second operand
        Copysign,
        // Equality comparison
        Equal,
        // Inequality comparison
        NotEqual,
        // Greater - than
        GreaterThan,
        // Less - than
        LessThan,
        // Greater than equal
        GreaterThanEqual,
        // Less than equal
        LessThanEqual,
        // Bitwise AND
        And,
        // Bitwise OR
        Or,
        // Bitwise XOR
        XOr,
        // Logical left shift
        LeftShift,
        // Logical right shift
        RightShift,
        // Sync no-op; async uses the host hook, otherwise also a no-op.
        Yield,
        // End the node invocation, or the current linked body.
        Return,
        // Call node or event; all args must be specified; use _ to discard outputs
        Call,
        // Defines a named exec/block entry, not a data value. Paramiters[0] holds its name.
        Label,
        // Panic: terminates execution with a trap diagnostic; never returns.
        Trap,
        // Requests a host debugger break; resumes at the next instruction.
        DebugBreak,
        // Inline the target body; its returns continue after this link.
        Link,
        // invalid instruction
        Invalid,
    };

    enum class OperandKind : unsigned int
    {
        Unresolved = 0,
        Register = 1,
        Value = 2,
        Variable = 4,
        Label = 8,
        Node = 16,
        Event = 32,
        ConstantArray = 64,
        Discard = 128,
        MemoryRange = 256
    };
    enum class SyntaxKind : unsigned char
    {
        Unknown,
        Register,
        Literal,
        Array,
        Name,
        Discard,
        Label,
        MemoryRange
    };
    struct Paramiter
    {
    public:
        // link restrictions
        enum FlowKind
        {
            Input,
            Output,
        };
        // | Type	  | Meaning					| WASM							| x86 - 64			  | GPU					 |
        // | ---------|-------------------------|-------------------------------|---------------------|----------------------|
        // | i32	  | 32 - bit integer bits	| Native						| Native			  | Baseline			 |
        // | i64	  | 64 - bit integer bits	| Native						| Native			  | Capability required	 |
        // | f32	  | 32 - bit float			| Native						| Native			  | Baseline			 |
        // | f64	  | 64 - bit float			| Native						| Native			  | Capability required	 |
        // | i8, i16  | Smaller integer storage	| Widen to i32 for arithmetic	| Native			  | Capability dependent |
        // | f16	  | Half precision float	| Requires lowering				| Extension dependent | Capability dependent |
        //ParamiterText <true / false / "string" / 'c' / Start / External.Call / <r0...r99>>
        VEUtils::String ParamiterText;

        FlowKind DefincionFlow = Input;
        TypeInfo DefincionType;
        bool IsBitField = false;
        const VariableDeclaration* StorageDeclaration = nullptr;
        SyntaxKind Syntax = SyntaxKind::Unknown;
        OperandKind Operand = OperandKind::Unresolved;
        size_t RegisterIndex = static_cast<size_t>(-1);
        ::MemoryRange Range;
        bool IsAddress = false;
        bool IsIndirect = false; // Type[addressRegister]: typed storage used as a call argument.
        VEUtils::String AddressSource;
        TypeInfo AddressType;
        bool IsReadOnly = false;
        bool TypeResolved = false;
        bool RuntimeType = false; // Raw register value type, not unresolved symbol binding.
        bool ElementsMatch = true;
        size_t ElementCount = 0, InvalidElement = 0;
        const NodeDeclaration* CallableDeclaration = nullptr;
        VEUtils::String ResolvedText; // Invalidates cached declaration identity if edited.
    };
    enum class OperandRole : unsigned char
    {
        None,
        Register,
        ValueType,
        Variable,
        Label,
        SelectOutput,
        SelectValues,
        Callable,
        CallArgument,
        MemoryRange
    };
    struct OperandRule
    {
        OperandRole Role = OperandRole::None;
        Paramiter::FlowKind Flow = Paramiter::Input;
        unsigned int Allowed = 0;
        bool Writable = false;
    };
    struct Contract
    {
        unsigned long long Minimum = 0, Maximum = 0;
        OperandRule Rules[4];
        bool Variadic = false;
        OperandRule Rule(size_t index) const
        {
            return Rules[index < (Variadic ? 3u : 4u) ? index : (Variadic ? 2u : 3u)];
        }
    };

private:
    struct InstructionKindMapEntry
    {
        const AssemblyInstruction::TypeKind KeyKind;
        const VEUtils::String String;
        template <unsigned long long Size>
        InstructionKindMapEntry(AssemblyInstruction::TypeKind Inkind, const char (&InCString)[Size])
            : KeyKind(Inkind), String(InCString)
        {
        }
    };
    static const InstructionKindMapEntry InstructionKindMap[AssemblyInstruction::TypeKind::Invalid];
    // Borrows the immutable table string; no allocation or copy on lookup.
    VOID_SCRIPT_CORE_API const VEUtils::String& InstructionKindToString(AssemblyInstruction::TypeKind InKind) const;

public:
    TypeKind Kind = Invalid;
    VEUtils::Array<Paramiter> Paramiters;
    VOID_SCRIPT_CORE_API bool GetExpectedParamiterCount(unsigned long long& OutMin, unsigned long long& OutMax);
    static VOID_SCRIPT_CORE_API bool GetContract(TypeKind, size_t operandCount, Contract&);
    static VOID_SCRIPT_CORE_API SyntaxKind ClassifySyntax(const VEUtils::String&);
    static VOID_SCRIPT_CORE_API const char* OperandRoleName(OperandRole);

    /// <summary>
    /// Constructs instruction from string
    /// </summary>
    /// <param name="string">The string.</param>
    // Parses name: or a known mnemonic with comma-separated dummy parameters and a required semicolon.
    // Failure writes a diagnostic and leaves this instruction unchanged.
    VOID_SCRIPT_CORE_API bool TryParshe(VEUtils::String& string);
    // Emits name: for labels, otherwise canonical mnemonic/operands and a terminating semicolon.
    VOID_SCRIPT_CORE_API VEUtils::String Generate();
};

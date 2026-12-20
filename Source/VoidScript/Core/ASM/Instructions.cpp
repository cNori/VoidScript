#include "Instructions.h"
#include "../../Diagnostic.h"

namespace
{
    bool IsInstructionSpace(char value)
    {
        return value == ' ' || value == '\t' || value == '\r' || value == '\n' || value == '\f' || value == '\v';
    }

    bool IsLabelName(const char* text, size_t length)
    {
        if (length == 0)
            return false;
        for (size_t i = 0; i < length; ++i)
        {
            const char value = text[i];
            const bool letter = (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') || value == '_';
            if (!letter && !(i != 0 && value >= '0' && value <= '9'))
                return false;
        }
        return true;
    }
} // namespace

bool AssemblyInstruction::TryParshe(VEUtils::String& string)
{
    auto fail = [](const char* text) -> bool
    {
        VEUtils::String message(text);
        Diagnostic::Write(message);
        return false;
    };

    // Remove comments without merging the tokens on either side. Quoted text is opaque.
    VEUtils::String source;
    source.Reserve(string.Length());
    const char* input = string.CStr();
    for (size_t i = 0; i < string.Length();)
    {
        const char value = input[i];
        if (value == '\0')
            return fail("error VS0001: Instruction contains an embedded null byte.");
        if (value == '\'' || value == '"')
        {
            const char quote = value;
            source.Append(input + i++, 1);
            bool closed = false;
            while (i < string.Length())
            {
                const char current = input[i];
                if (current == '\0' || current == '\r' || current == '\n')
                    return fail("error VS0001: Unterminated quoted parameter.");
                source.Append(input + i++, 1);
                if (current == '\\')
                {
                    if (i == string.Length() || input[i] == '\0' || input[i] == '\r' || input[i] == '\n')
                        return fail("error VS0001: Unterminated quoted parameter.");
                    source.Append(input + i++, 1);
                }
                else if (current == quote)
                {
                    closed = true;
                    break;
                }
            }
            if (!closed)
                return fail("error VS0001: Unterminated quoted parameter.");
        }
        else if (value == '/' && i + 1 < string.Length() && input[i + 1] == '/')
        {
            i += 2;
            while (i < string.Length() && input[i] != '\r' && input[i] != '\n')
                ++i;
            source.Append(" ");
        }
        else if (value == '/' && i + 1 < string.Length() && input[i + 1] == '*')
        {
            i += 2;
            while (i + 1 < string.Length() && !(input[i] == '*' && input[i + 1] == '/'))
                ++i;
            if (i + 1 >= string.Length())
                return fail("error VS0001: Unterminated block comment.");
            i += 2;
            source.Append(" ");
        }
        else
            source.Append(input + i++, 1);
    }

    const char* text = source.CStr();
    const size_t length = source.Length();
    size_t position = 0;
    while (position < length && IsInstructionSpace(text[position]))
        ++position;
    AssemblyInstruction parsed;
    size_t end = length;
    while (end > position && IsInstructionSpace(text[end - 1]))
        --end;
    if (end > position && text[end - 1] == ':')
    {
        --end;
        while (end > position && IsInstructionSpace(text[end - 1]))
            --end;
        if (!IsLabelName(text + position, end - position))
            return fail("error VS0006: Invalid label name; expected [A-Za-z_][A-Za-z0-9_]* followed by ':'.");
        Paramiter parameter;
        parameter.ParamiterText.Assign(text + position, end - position);
        parameter.DefincionFlow = Paramiter::Output;
        parsed.Paramiters.Add(static_cast<Paramiter&&>(parameter));
        Kind = Label;
        Paramiters = static_cast<VEUtils::Array<Paramiter>&&>(parsed.Paramiters);
        return true;
    }
    const size_t mnemonicStart = position;
    while (position < length && !IsInstructionSpace(text[position]) && text[position] != ';')
        ++position;
    const size_t mnemonicLength = position - mnemonicStart;
    if (mnemonicLength == 0)
        return fail("error VS0002: Expected an instruction mnemonic.");

    for (const auto& entry : InstructionKindMap)
    {
        if (entry.String.Length() == mnemonicLength &&
            memcmp(entry.String.CStr(), text + mnemonicStart, mnemonicLength) == 0)
        {
            parsed.Kind = entry.KeyKind;
            break;
        }
    }
    if (parsed.Kind == Invalid)
    {
        VEUtils::String message("error VS0002: Unknown instruction '");
        message.Append(text + mnemonicStart, mnemonicLength);
        message.Append("'.");
        Diagnostic::Write(message);
        return false;
    }
    while (position < length && IsInstructionSpace(text[position]))
        ++position;

    // Only split operands. Their text remains a dummy until variable parsing exists.
    VEUtils::Array<char> brackets;
    size_t start = position;
    char quote = '\0';
    bool afterComma = false;
    auto addParameter = [&](size_t end) -> bool
    {
        while (start < end && IsInstructionSpace(text[start]))
            ++start;
        while (end > start && IsInstructionSpace(text[end - 1]))
            --end;
        if (start == end)
            return false;
        Paramiter parameter;
        parameter.ParamiterText.Assign(text + start, end - start);
        parameter.Syntax = ClassifySyntax(parameter.ParamiterText);
        return parsed.Paramiters.Add(static_cast<Paramiter&&>(parameter));
    };
    for (; position < length; ++position)
    {
        const char value = text[position];
        if (quote != '\0')
        {
            if (value == '\\')
                ++position; // Quoted escapes were checked above.
            else if (value == quote)
                quote = '\0';
            continue;
        }
        if (value == '\'' || value == '"')
            quote = value;
        else if (value == '(' || value == '[' || value == '{')
            brackets.Add(value);
        else if (value == ')' || value == ']' || value == '}')
        {
            const char expected = value == ')' ? '(' : value == ']' ? '[' : '{';
            if (brackets.IsEmpty() || brackets[brackets.Count() - 1] != expected)
                return fail("error VS0003: Mismatched parameter brackets.");
            brackets.RemoveAt(brackets.Count() - 1);
        }
        else if (value == ';')
        {
            if (!brackets.IsEmpty())
                return fail("error VS0003: Unexpected semicolon inside a parameter.");
            break;
        }
        else if (value == ',' && brackets.IsEmpty())
        {
            if (!addParameter(position))
                return fail("error VS0003: Missing parameter before comma.");
            start = position + 1;
            afterComma = true;
        }
    }
    if (!brackets.IsEmpty())
        return fail("error VS0003: Unclosed parameter brackets.");
    if (position == length)
        return fail("error VS0003: Invalid instruction format; expected a terminating semicolon.");
    if (!addParameter(position) && afterComma)
        return fail("error VS0003: Missing parameter after comma.");
    if (position < length)
    {
        ++position; // Required terminating semicolon.
        while (position < length && IsInstructionSpace(text[position]))
            ++position;
        if (position != length)
            return fail("error VS0003: Expected one instruction; unexpected text follows the semicolon.");
    }

    unsigned long long minimum = 0, maximum = 0;
    parsed.GetExpectedParamiterCount(minimum, maximum);
    if (parsed.Paramiters.Count() < minimum || parsed.Paramiters.Count() > maximum)
    {
        VEUtils::String message("error VS0004: '");
        message.Append(parsed.InstructionKindToString(parsed.Kind).CStr());
        message.Append("' expects ");
        auto appendNumber = [&](unsigned long long number)
        {
            char digits[20];
            size_t count = 0;
            do
            {
                digits[count++] = static_cast<char>('0' + number % 10);
                number /= 10;
            } while (number);
            while (count)
                message.Append(digits + --count, 1);
        };
        appendNumber(minimum);
        if (maximum == ~0ULL)
            message.Append(" or more");
        else if (minimum != maximum)
        {
            message.Append(" to ");
            appendNumber(maximum);
        }
        message.Append(" parameters; received ");
        appendNumber(parsed.Paramiters.Count());
        message.Append(".");
        Diagnostic::Write(message);
        return false;
    }
    Kind = parsed.Kind;
    Paramiters = static_cast<VEUtils::Array<Paramiter>&&>(parsed.Paramiters);
    return true;
}

VEUtils::String AssemblyInstruction::Generate()
{
    unsigned long long minimum = 0, maximum = 0;
    if (!GetExpectedParamiterCount(minimum, maximum) || Paramiters.Count() < minimum || Paramiters.Count() > maximum)
    {
        VEUtils::String message(
            "error VS0005: Cannot generate an instruction with an invalid kind or parameter count.");
        Diagnostic::Write(message);
        return VEUtils::String();
    }
    if (Kind == Label)
    {
        const auto& name = Paramiters[0].ParamiterText;
        if (!IsLabelName(name.CStr(), name.Length()))
        {
            VEUtils::String message("error VS0006: Cannot generate a label; expected name [A-Za-z_][A-Za-z0-9_]*.");
            Diagnostic::Write(message);
            return VEUtils::String();
        }
        VEUtils::String result(name);
        result.Append(":");
        return result;
    }
    VEUtils::String result(InstructionKindToString(Kind));
    for (size_t i = 0; i < Paramiters.Count(); ++i)
    {
        const auto& text = Paramiters[i].ParamiterText;
        if (text.IsEmpty())
        {
            VEUtils::String message("error VS0005: Cannot generate an instruction with an empty dummy parameter.");
            Diagnostic::Write(message);
            return VEUtils::String();
        }
        result.Append(i == 0 ? " " : ", ");
        result.Append(text.CStr(), text.Length());
    }
    result.Append(";");
    return result;
}

AssemblyInstruction::SyntaxKind AssemblyInstruction::ClassifySyntax(const VEUtils::String& text)
{
    if (text.IsEmpty())
        return SyntaxKind::Unknown;
    if (text.Equals(VEUtils::String("_")))
        return SyntaxKind::Discard;
    if (text[0] == '[')
        return SyntaxKind::Array;
    if (strchr(text.CStr(), '['))
        return SyntaxKind::MemoryRange;
    if (text[0] == '\'' || text[0] == '"' || text[0] == '+' || text[0] == '-' || (text[0] >= '0' && text[0] <= '9') ||
        text.Equals(VEUtils::String("true")) || text.Equals(VEUtils::String("false")) ||
        text.Equals(VEUtils::String("null")))
        return SyntaxKind::Literal;
    if (text.Length() > 1 && text[0] == 'r')
    {
        bool digits = true;
        for (size_t i = 1; i < text.Length(); ++i)
            if (text[i] < '0' || text[i] > '9')
                digits = false;
        if (digits)
            return SyntaxKind::Register;
    }
    return SyntaxKind::Name;
}
const char* AssemblyInstruction::OperandRoleName(OperandRole role)
{
    switch (role)
    {
    case OperandRole::MemoryRange:
        return "typed memory range";
    case OperandRole::Register:
        return "register r0..r99";
    case OperandRole::ValueType:
        return "constant int/bool/float/enum or register";
    case OperandRole::Variable:
        return "variable storage";
    case OperandRole::Label:
        return "exec label";
    case OperandRole::SelectOutput:
        return "writable valuetype (register)";
    case OperandRole::SelectValues:
        return "constant valuetype array or variadic values";
    case OperandRole::Callable:
        return "resolved node or event";
    case OperandRole::CallArgument:
        return "argument matching the resolved signature";
    default:
        return "no operand";
    }
}
bool AssemblyInstruction::GetContract(TypeKind kind, size_t count, Contract& out)
{
    out = {};
    using R = OperandRole;
    using K = OperandKind;
    using F = Paramiter;
    const unsigned int reg = unsigned(K::Register), value = reg | unsigned(K::Value), var = unsigned(K::Variable),
                       label = unsigned(K::Label);
    const auto rule = [](R role, F::FlowKind flow, unsigned int allowed, bool writable = false)
    {
        OperandRule r;
        r.Role = role;
        r.Flow = flow;
        r.Allowed = allowed;
        r.Writable = writable;
        return r;
    };
    const auto output = rule(R::Register, F::Output, reg, true), input = rule(R::ValueType, F::Input, value),
               range = rule(R::MemoryRange, F::Input, unsigned(K::MemoryRange));
    switch (kind)
    {
    case Add:
    case Subtract:
    case Divide:
    case Multiply:
    case Remainder:
    case Min:
    case Max:
    case Nearest:
    case Copysign:
    case Equal:
    case NotEqual:
    case GreaterThan:
    case LessThan:
    case GreaterThanEqual:
    case LessThanEqual:
    case And:
    case Or:
    case XOr:
    case LeftShift:
    case RightShift:
        out.Minimum = out.Maximum = 3;
        out.Rules[0] = output;
        out.Rules[1] = out.Rules[2] = input;
        break;
    case Ceil:
    case Floor:
    case Truncate:
    case Absolute:
    case Negation:
    case Sqrt:
    case Move:
        out.Minimum = out.Maximum = 2;
        out.Rules[0] = output;
        out.Rules[1] = input;
        break;
    case Load:
        out.Minimum = out.Maximum = 2;
        out.Rules[0] = output;
        out.Rules[1] = rule(R::Variable, F::Input, var);
        break;
    case Store:
        out.Minimum = out.Maximum = 2;
        out.Rules[0] = rule(R::Register, F::Input, reg);
        out.Rules[1] = rule(R::Variable, F::Output, var, true);
        break;
    case Copy:
        out.Minimum = out.Maximum = 4;
        out.Rules[0] = out.Rules[2] = rule(R::Register, F::Input, reg);
        out.Rules[1] = out.Rules[3] = range;
        break;
    case Fill:
        out.Minimum = out.Maximum = 3;
        out.Rules[0] = rule(R::Register, F::Input, reg);
        out.Rules[1] = range;
        out.Rules[2] = rule(R::ValueType, F::Input, value | var);
        break;
    case New:
        out.Minimum = out.Maximum = 2;
        out.Rules[0] = output;
        out.Rules[1] = range;
        break;
    case Free:
        out.Minimum = out.Maximum = 1;
        out.Rules[0] = rule(R::Register, F::Input, reg);
        break;
    case Cast:
    case ReinterpretCast:
        out.Minimum = out.Maximum = 2;
        out.Rules[0] = out.Rules[1] = range;
        break;
    case Jump:
        out.Minimum = 1;
        out.Maximum = 2;
        if (count == 1)
            out.Rules[0] = rule(R::Label, F::Output, label);
        else
        {
            out.Rules[0] = input;
            out.Rules[1] = rule(R::Label, F::Output, label);
        }
        break;
    case Link:
        out.Minimum = out.Maximum = 1;
        out.Rules[0] = rule(R::Label, F::Input, label);
        break;
    case Select:
        out.Minimum = 3;
        out.Maximum = ~0ULL;
        out.Variadic = true;
        out.Rules[0] = input;
        out.Rules[1] = rule(R::SelectOutput, F::Output, value, true);
        out.Rules[2] = rule(R::SelectValues, F::Input, value | (count == 3 ? unsigned(K::ConstantArray) : 0));
        break;
    case Call:
        out.Minimum = 1;
        out.Maximum = ~0ULL;
        out.Variadic = true;
        out.Rules[0] = rule(R::Callable, F::Input, unsigned(K::Node) | unsigned(K::Event));
        out.Rules[1] = out.Rules[2] =
            rule(R::CallArgument, F::Input, value | var | label | unsigned(K::ConstantArray) | unsigned(K::Discard));
        break;
    case Yield:
    case Return:
    case Trap:
    case DebugBreak:
        break;
    case Label:
        out.Minimum = out.Maximum = 1;
        out.Rules[0] = rule(R::Label, F::Output, label);
        break;
    default:
        return false;
    }
    return true;
}
bool AssemblyInstruction::GetExpectedParamiterCount(unsigned long long& minimum, unsigned long long& maximum)
{
    Contract format;
    const bool valid = GetContract(Kind, Paramiters.Count(), format);
    minimum = format.Minimum;
    maximum = format.Maximum;
    return valid;
}

const AssemblyInstruction::InstructionKindMapEntry
    AssemblyInstruction::InstructionKindMap[AssemblyInstruction::TypeKind::Invalid] = {
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Add, "add"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Subtract, "sub"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Divide, "div"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Multiply, "mul"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Remainder, "rem"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Jump, "jump"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Select, "select"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Load, "load"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Store, "store"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Move, "move"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Copy, "copy"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Fill, "fill"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::New, "new"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Free, "free"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Cast, "cast"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::ReinterpretCast, "rcast"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Min, "min"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Max, "max"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Nearest, "nearest"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Ceil, "ceil"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Floor, "floor"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Truncate, "trunc"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Absolute, "abs"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Negation, "neg"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Sqrt, "sqrt"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Copysign, "copysign"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Equal, "equal"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::NotEqual, "nequal"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::GreaterThan, "gthan"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::LessThan, "lthan"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::GreaterThanEqual, "gtequal"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::LessThanEqual, "ltequal"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::And, "and"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Or, "or"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::XOr, "xor"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::LeftShift, "lshift"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::RightShift, "rshift"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Yield, "yield"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Return, "ret"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Call, "call"),
        // Labels have no mnemonic; they use the separate name: syntax.
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Label, ""),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Trap, "trap"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::DebugBreak, "debugbreak"),
        AssemblyInstruction::InstructionKindMapEntry(AssemblyInstruction::TypeKind::Link, "link"),

};

const VEUtils::String& AssemblyInstruction::InstructionKindToString(TypeKind kind) const
{
    return InstructionKindMap[kind].String;
}

#include "AutomationProgram.h"
#include "Internal/InterpreterValues.h"
#include "../Text/Tokenizer.h"
#include <stdio.h>
#include <string.h>
#include <limits.h>
namespace VoidScriptRuntime
{
    using I = AssemblyInstruction;
    using namespace InterpreterDetail;
    namespace
    {
        // Version-1 wire IDs are positions in this frozen table, not compiler enum ordinals.
        const I::TypeKind WireOps[] = {I::Move,
                                       I::Load,
                                       I::Store,
                                       I::Add,
                                       I::Subtract,
                                       I::Multiply,
                                       I::Divide,
                                       I::Remainder,
                                       I::Min,
                                       I::Max,
                                       I::Ceil,
                                       I::Floor,
                                       I::Truncate,
                                       I::Absolute,
                                       I::Negation,
                                       I::Sqrt,
                                       I::Copysign,
                                       I::Equal,
                                       I::NotEqual,
                                       I::GreaterThan,
                                       I::LessThan,
                                       I::GreaterThanEqual,
                                       I::LessThanEqual,
                                       I::And,
                                       I::Or,
                                       I::XOr,
                                       I::LeftShift,
                                       I::RightShift,
                                       I::Jump,
                                       I::Return,
                                       I::Yield};
        const Scalar WireTypes[] = {Scalar::Unset,
                                    Scalar::I8,
                                    Scalar::U8,
                                    Scalar::I16,
                                    Scalar::U16,
                                    Scalar::I32,
                                    Scalar::U32,
                                    Scalar::I64,
                                    Scalar::U64,
                                    Scalar::F16,
                                    Scalar::F32,
                                    Scalar::F64,
                                    Scalar::Boolean};
        unsigned WireType(Scalar type)
        {
            for (unsigned n = 1; n < sizeof(WireTypes) / sizeof(*WireTypes); ++n)
                if (WireTypes[n] == type)
                    return n;
            return 0;
        }
        unsigned WireOp(I::TypeKind kind)
        {
            for (unsigned n = 0; n < sizeof(WireOps) / sizeof(*WireOps); ++n)
                if (WireOps[n] == kind)
                    return n + 1;
            return 0;
        }
        bool Identifier(const AutomationProgram::Text& name)
        {
            if (name.IsEmpty() || !(VEUtils::IsLetter(name[0]) || name[0] == '_'))
                return false;
            for (size_t n = 1; n < name.Length(); ++n)
                if (!VEUtils::IsLetterOrDigit(name[n]) && name[n] != '_')
                    return false;
            return !AssemblyRegister::HasSyntax(name);
        }
        const char* TypeName(Scalar type)
        {
            switch (type)
            {
            case Scalar::I8:
                return "byte";
            case Scalar::U8:
                return "ubyte";
            case Scalar::I16:
                return "short";
            case Scalar::U16:
                return "ushort";
            case Scalar::I32:
                return "int";
            case Scalar::U32:
                return "uint";
            case Scalar::I64:
                return "long";
            case Scalar::U64:
                return "ulong";
            case Scalar::F16:
                return "half";
            case Scalar::F32:
                return "float";
            case Scalar::F64:
                return "double";
            case Scalar::Boolean:
                return "bool";
            default:
                return "invalid";
            }
        }
    } // namespace
    struct AutomationProgram::Impl
    {
        enum class Tag : unsigned char
        {
            Register = 1,
            Parameter = 2,
            Literal = 3
        };
        struct Operand
        {
            Tag Kind = Tag::Register;
            size_t Index = 0;
            RegisterWord Value;
        };
        struct Op
        {
            I::TypeKind Kind = I::Invalid;
            unsigned Count = 0;
            Operand Args[3];
            size_t Target = SIZE_MAX;
        };
        Text Name;
        Array<Parameter> Params;
        Array<Op> Code;
        Array<Argument> Bound;
        Array<RegisterWord> Values;
        RegisterWord Regs[100] = {};
        State Status = State::Empty;
        size_t PC = 0;
        static bool Fail(Text& error, const char* message)
        {
            error = Text(message);
            return false;
        }
        bool Validate(Text& error) const
        {
            if (!Identifier(Name) || !Code.Count())
                return Fail(error, "Invalid automation function name or empty body.");
            for (size_t n = 0; n < Params.Count(); ++n)
            {
                const auto& p = Params[n];
                if (!Identifier(p.Name) || !WireType(p.Type) || (p.Output && p.ReadOnly))
                    return Fail(error, "Invalid restricted parameter.");
                for (size_t j = 0; j < n; ++j)
                    if (Params[j].Name.Equals(p.Name))
                        return Fail(error, "Duplicate parameter name.");
            }
            for (size_t n = 0; n < Code.Count(); ++n)
            {
                const auto& op = Code[n];
                I::Contract contract;
                if (!WireOp(op.Kind) || !I::GetContract(op.Kind, op.Count, contract) || op.Count < contract.Minimum ||
                    op.Count > contract.Maximum)
                    return Fail(error, "Instruction is unavailable or malformed in restricted mode.");
                if (op.Kind == I::Jump && op.Target >= Code.Count())
                    return Fail(error, "Branch target is outside the program.");
                const size_t count = op.Kind == I::Jump ? op.Count - 1 : op.Count;
                for (size_t p = 0; p < count; ++p)
                {
                    const auto& arg = op.Args[p];
                    if (arg.Kind == Tag::Register)
                    {
                        if (arg.Index >= 100)
                            return Fail(error, "Register index is outside r0..r99.");
                    }
                    else if (arg.Kind == Tag::Parameter)
                    {
                        if (arg.Index >= Params.Count())
                            return Fail(error, "Invalid IO parameter index.");
                    }
                    else if (arg.Kind == Tag::Literal)
                    {
                        if (!WireType(arg.Value.Type) || (arg.Value.Bits & ~Mask(arg.Value.Type)) ||
                            (arg.Value.Type == Scalar::Boolean && arg.Value.Bits > 1))
                            return Fail(error, "Invalid scalar literal encoding.");
                    }
                    else
                        return Fail(error, "Unknown operand encoding.");
                    const bool parameter = op.Kind == I::Load && p == 1 || op.Kind == I::Store && p == 1;
                    if (parameter != (arg.Kind == Tag::Parameter))
                        return Fail(error, "load/store may access only declared parameters.");
                    if (op.Kind == I::Store && p == 1 && Params[arg.Index].ReadOnly)
                        return Fail(error, "Cannot write a const IO parameter.");
                    if ((p == 0 && op.Kind != I::Jump) || (op.Kind == I::Store && p == 0))
                        if (arg.Kind != Tag::Register)
                            return Fail(error, "Instruction requires a register operand.");
                }
            }
            return true;
        }
        bool Read(const Operand& arg, RegisterWord& value, Text& error)
        {
            if (arg.Kind == Tag::Literal)
                value = arg.Value;
            else if (arg.Kind == Tag::Register)
                value = Regs[arg.Index];
            else
            {
                const auto& p = Params[arg.Index];
                value = Values[arg.Index];
                if (p.Reference && (!p.Output || value.Type != Scalar::Unset))
                {
                    value = {0, p.Type};
                    memcpy(&value.Bits, Bound[arg.Index].Address, Interpreter::ScalarSize(p.Type));
                }
            }
            if (value.Type == Scalar::Boolean)
                value = {uint64_t(value.Bits != 0), Scalar::I32};
            return value.Type != Scalar::Unset || Fail(error, "Read of an uninitialized register/output parameter.");
        }
        bool Store(const Operand& arg, RegisterWord value, Text& error)
        {
            const auto& p = Params[arg.Index];
            if (value.Type != p.Type && !(p.Type == Scalar::Boolean && value.Type == Scalar::I32 && value.Bits <= 1))
                return Fail(error, "IO store type does not match the declared parameter.");
            value.Type = p.Type;
            Values[arg.Index] = value;
            if (p.Reference)
                memcpy(Bound[arg.Index].Address, &value.Bits, Interpreter::ScalarSize(p.Type));
            return true;
        }
    };
    AutomationProgram::AutomationProgram() : _impl(new Impl) {}
    AutomationProgram::~AutomationProgram()
    {
        delete _impl;
    }
    const AutomationProgram::Array<AutomationProgram::Parameter>& AutomationProgram::Parameters() const
    {
        return _impl->Params;
    }
    AutomationProgram::State AutomationProgram::GetState() const
    {
        return _impl->Status;
    }
    size_t AutomationProgram::ProgramCounter() const
    {
        return _impl->PC;
    }
    bool AutomationProgram::Assemble(const Text& source, Text& error)
    {
        return Assemble(source, Limits{}, error);
    }
    bool AutomationProgram::Assemble(const Text& source, const Limits& limits, Text& error)
    {
        error.Clear();
        if (source.Length() > limits.Bytes)
            return Impl::Fail(error, "Automation source exceeds the host limit.");
        Impl next;
        Array<Tokenizer::Token> tokens;
        for (const auto& token : Tokenizer::Tokenize(source))
        {
            if (token.kind == Tokenizer::Token::Invalid)
                return Impl::Fail(error, "Invalid source token.");
            if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                tokens.Add(token);
        }
        size_t at = 0;
        const auto is = [&](const char* value) { return at < tokens.Count() && tokens[at].text.Equals(Text(value)); };
        const auto take = [&](const char* value)
        {
            if (!is(value))
                return false;
            ++at;
            return true;
        };
        if (!take("asm") || at >= tokens.Count())
            return Impl::Fail(error, "Expected asm program(parameters) { instructions }.");
        next.Name = tokens[at++].text;
        if (!Identifier(next.Name) || !take("("))
            return Impl::Fail(error, "Invalid automation function declaration.");
        while (!is(")"))
        {
            Parameter p;
            if (take("in"))
                p.Output = false;
            else if (take("out"))
                p.Output = true;
            else
                return Impl::Fail(error, "Expected in/out parameter.");
            p.ReadOnly = take("const");
            if (at >= tokens.Count())
                return Impl::Fail(error, "Missing parameter type.");
            const auto type = tokens[at++].text;
            for (auto candidate : WireTypes)
                if (candidate != Scalar::Unset && type.Equals(Text(TypeName(candidate))))
                    p.Type = candidate;
            if (!WireType(p.Type))
                return Impl::Fail(error, "Restricted IO parameters must be built-in scalar types.");
            p.Reference = take("&");
            if (at >= tokens.Count())
                return Impl::Fail(error, "Missing parameter name.");
            p.Name = tokens[at++].text;
            next.Params.Add(p);
            if (next.Params.Count() > limits.Parameters)
                return Impl::Fail(error, "Too many IO parameters.");
            if (is(")"))
                break;
            if (!take(",") || is(")"))
                return Impl::Fail(error, "Expected another parameter after comma.");
        }
        if (!take(")") || !take("{"))
            return Impl::Fail(error, "Expected automation body.");
        struct Label
        {
            Text Name;
            size_t PC;
        };
        struct Branch
        {
            Text Label;
            size_t PC;
        };
        Array<Label> labels;
        Array<Branch> branches;
        while (!is("}"))
        {
            if (at >= tokens.Count())
                return Impl::Fail(error, "Missing closing automation brace.");
            const auto first = tokens[at++].text;
            if (take(":"))
            {
                if (!Identifier(first))
                    return Impl::Fail(error, "Invalid label name.");
                for (const auto& label : labels)
                    if (label.Name.Equals(first))
                        return Impl::Fail(error, "Duplicate label.");
                labels.Add({first, next.Code.Count()});
                continue;
            }
            Text statement = first;
            statement.Append(" ");
            while (at < tokens.Count() && !is(";") && !is("}"))
                statement.Append(tokens[at++].text);
            if (!take(";"))
                return Impl::Fail(error, "Expected instruction ending in ';'.");
            statement.Append(";");
            I instruction;
            if (!instruction.TryParshe(statement) || !WireOp(instruction.Kind))
                return Impl::Fail(error, "Instruction is not available in restricted mode.");
            Impl::Op op;
            op.Kind = instruction.Kind;
            op.Count = unsigned(instruction.Paramiters.Count());
            if (op.Count > 3)
                return Impl::Fail(error, "Too many instruction operands.");
            for (size_t p = 0; p < op.Count; ++p)
            {
                const auto& text = instruction.Paramiters[p].ParamiterText;
                if (op.Kind == I::Jump && p + 1 == op.Count)
                {
                    branches.Add({text, next.Code.Count()});
                    continue;
                }
                auto& arg = op.Args[p];
                size_t reg;
                if (AssemblyRegister::TryParse(text, reg))
                {
                    arg.Kind = Impl::Tag::Register;
                    arg.Index = reg;
                    continue;
                }
                bool found = false;
                for (size_t n = 0; n < next.Params.Count(); ++n)
                    if (next.Params[n].Name.Equals(text))
                    {
                        arg.Kind = Impl::Tag::Parameter;
                        arg.Index = n;
                        found = true;
                        break;
                    }
                if (found)
                    continue;
                arg.Kind = Impl::Tag::Literal;
                if (!Literal(text.CStr(), arg.Value) || !WireType(arg.Value.Type))
                    return Impl::Fail(
                        error, "Only registers, scalar literals, labels and declared IO parameters are available.");
            }
            next.Code.Add(op);
            if (next.Code.Count() > limits.Instructions)
                return Impl::Fail(error, "Too many automation instructions.");
        }
        if (!take("}") || at != tokens.Count())
            return Impl::Fail(error,
                              "Only one asm program is allowed; imports, attributes and containers are unavailable.");
        for (const auto& branch : branches)
        {
            bool found = false;
            for (const auto& label : labels)
                if (label.Name.Equals(branch.Label))
                {
                    next.Code[branch.PC].Target = label.PC;
                    found = true;
                    break;
                }
            if (!found)
                return Impl::Fail(error, "Undefined branch label.");
        }
        if (!next.Validate(error))
            return false;
        next.Status = State::Ready;
        *_impl = static_cast<Impl&&>(next);
        return true;
    }
    bool AutomationProgram::Begin(const Argument* args, size_t count, Text& error)
    {
        error.Clear();
        auto& vm = *_impl;
        if (!vm.Code.Count() || count != vm.Params.Count() || (count && !args))
            return Impl::Fail(error, "IO bindings do not match the program.");
        Array<Argument> bound;
        Array<RegisterWord> values;
        for (size_t n = 0; n < count; ++n)
        {
            const auto& p = vm.Params[n];
            const auto& a = args[n];
            if (!a.Address || a.Type != p.Type || a.Size < Interpreter::ScalarSize(p.Type) ||
                ((p.Output || p.Reference && !p.ReadOnly) && !a.Writable))
                return Impl::Fail(error, "Host IO binding type, size or access permission does not match.");
            RegisterWord value;
            if (!p.Output)
            {
                value = {0, p.Type};
                memcpy(&value.Bits, a.Address, Interpreter::ScalarSize(p.Type));
            }
            bound.Add(a);
            values.Add(value);
        }
        vm.Bound = static_cast<Array<Argument>&&>(bound);
        vm.Values = static_cast<Array<RegisterWord>&&>(values);
        for (auto& reg : vm.Regs)
            reg = {};
        vm.PC = 0;
        vm.Status = State::Ready;
        return true;
    }
    AutomationProgram::State AutomationProgram::Step(size_t budget, Text& error)
    {
        auto& vm = *_impl;
        error.Clear();
        if (vm.Status != State::Ready && vm.Status != State::Yielded && vm.Status != State::BudgetExhausted)
            return vm.Status;
        if (vm.Bound.Count() != vm.Params.Count())
        {
            Impl::Fail(error, "Bind IO before execution.");
            return vm.Status = State::Failed;
        }
        while (budget--)
        {
            if (vm.PC >= vm.Code.Count())
            {
                Impl::Fail(error, "Execution fell off the end without ret.");
                return vm.Status = State::Failed;
            }
            const auto& op = vm.Code[vm.PC];
            RegisterWord a, b, result;
            if (op.Kind == I::Return)
            {
                for (size_t n = 0; n < vm.Params.Count(); ++n)
                    if (vm.Params[n].Output && vm.Values[n].Type == Scalar::Unset)
                    {
                        Impl::Fail(error, "An output parameter has not been assigned.");
                        return vm.Status = State::Failed;
                    }
                for (size_t n = 0; n < vm.Params.Count(); ++n)
                    if (vm.Params[n].Output && !vm.Params[n].Reference)
                        memcpy(vm.Bound[n].Address, &vm.Values[n].Bits, Interpreter::ScalarSize(vm.Params[n].Type));
                return vm.Status = State::Completed;
            }
            if (op.Kind == I::Yield)
            {
                ++vm.PC;
                return vm.Status = State::Yielded;
            }
            if (op.Kind == I::Jump)
            {
                if (op.Count == 1)
                {
                    vm.PC = op.Target;
                    continue;
                }
                if (!vm.Read(op.Args[0], a, error))
                    return vm.Status = State::Failed;
                vm.PC = Truth(a) ? op.Target : vm.PC + 1;
                continue;
            }
            if (op.Kind == I::Load || op.Kind == I::Move)
            {
                if (!vm.Read(op.Args[1], a, error))
                    return vm.Status = State::Failed;
                vm.Regs[op.Args[0].Index] = a;
            }
            else if (op.Kind == I::Store)
            {
                if (!vm.Read(op.Args[0], a, error) || !vm.Store(op.Args[1], a, error))
                    return vm.Status = State::Failed;
            }
            else
            {
                if (!vm.Read(op.Args[1], a, error) || (op.Count == 3 && !vm.Read(op.Args[2], b, error)))
                    return vm.Status = State::Failed;
                size_t operand = 0;
                const auto failure = EvaluateScalar(op.Kind, a, b, op.Count == 2, result, operand);
                if (failure != ExecutionError::None)
                {
                    char text[120];
                    snprintf(text,
                             sizeof(text),
                             "Arithmetic error %u at instruction %zu operand %zu.",
                             unsigned(failure),
                             vm.PC,
                             operand);
                    error = Text(text);
                    return vm.Status = State::Failed;
                }
                vm.Regs[op.Args[0].Index] = result;
            }
            ++vm.PC;
        }
        return vm.Status = State::BudgetExhausted;
    }
    // Wire encoding: little-endian lengths/indices, scalar bit patterns, no native
    // struct dumps, pointers or reflection IDs. Decode is transactional and bounded.
    bool AutomationProgram::Encode(Bytes& output, Text& error) const
    {
        error.Clear();
        if (!_impl->Validate(error))
            return false;
        Bytes bytes;
        const auto put = [&](uint64_t value, unsigned width)
        {
            for (unsigned n = 0; n < width; ++n)
                bytes.Add(static_cast<unsigned char>(value >> (n * 8)));
        };
        const auto string = [&](const Text& value)
        {
            put(value.Length(), 2);
            for (size_t n = 0; n < value.Length(); ++n)
                put(static_cast<unsigned char>(value[n]), 1);
        };
        if (_impl->Name.Length() > 65535 || _impl->Params.Count() > 65535 || _impl->Code.Count() > UINT32_MAX)
            return Impl::Fail(error, "Program is too large for wire format v1.");
        for (char c : "VAB1")
            if (c)
                put(c, 1);
        put(1, 2);
        put(0, 2);
        put(0, 4);
        put(_impl->Params.Count(), 2);
        put(0, 2);
        put(_impl->Code.Count(), 4);
        string(_impl->Name);
        for (const auto& p : _impl->Params)
        {
            if (p.Name.Length() > 65535)
                return Impl::Fail(error, "Parameter name is too large.");
            string(p.Name);
            put(WireType(p.Type), 1);
            put((p.Output ? 1 : 0) | (p.Reference ? 2 : 0) | (p.ReadOnly ? 4 : 0), 1);
        }
        for (const auto& op : _impl->Code)
        {
            put(WireOp(op.Kind), 1);
            put(op.Count, 1);
            if (op.Kind == I::Jump)
                put(op.Target, 4);
            const size_t count = op.Kind == I::Jump ? op.Count - 1 : op.Count;
            for (size_t n = 0; n < count; ++n)
            {
                const auto& a = op.Args[n];
                put(unsigned(a.Kind), 1);
                if (a.Kind == Impl::Tag::Register)
                    put(a.Index, 1);
                else if (a.Kind == Impl::Tag::Parameter)
                    put(a.Index, 2);
                else
                {
                    put(WireType(a.Value.Type), 1);
                    put(a.Value.Bits, 8);
                }
            }
        }
        if (bytes.Count() > UINT32_MAX)
            return Impl::Fail(error, "Bytecode exceeds the v1 length limit.");
        for (unsigned n = 0; n < 4; ++n)
            bytes[8 + n] = static_cast<unsigned char>(bytes.Count() >> (n * 8));
        output = static_cast<Bytes&&>(bytes);
        return true;
    }
    bool AutomationProgram::Decode(const void* data, size_t size, Text& error)
    {
        return Decode(data, size, Limits{}, error);
    }
    bool AutomationProgram::Decode(const void* data, size_t size, const Limits& limits, Text& error)
    {
        error.Clear();
        if (!data || size < 22 || size > limits.Bytes)
            return Impl::Fail(error, "Invalid bytecode size.");
        const auto* bytes = static_cast<const unsigned char*>(data);
        size_t at = 0;
        bool okay = true;
        const auto get = [&](unsigned width) -> uint64_t
        {
            if (width > size - at)
            {
                okay = false;
                return 0;
            }
            uint64_t result = 0;
            for (unsigned n = 0; n < width; ++n)
                result |= uint64_t(bytes[at++]) << (8 * n);
            return result;
        };
        const auto string = [&]()
        {
            Text text;
            size_t length = size_t(get(2));
            if (length > size - at)
            {
                okay = false;
                return text;
            }
            text.Append(reinterpret_cast<const char*>(bytes + at), length);
            at += length;
            return text;
        };
        if (memcmp(bytes, "VAB1", 4))
            return Impl::Fail(error, "Unknown bytecode magic.");
        at = 4;
        if (get(2) != 1 || get(2) != 0 || get(4) != size)
            return Impl::Fail(error, "Unsupported bytecode version, flags or total length.");
        const size_t params = size_t(get(2));
        if (get(2) != 0)
            return Impl::Fail(error, "Invalid reserved header.");
        const size_t count = size_t(get(4));
        if (params > limits.Parameters || count > limits.Instructions || count > size / 2)
            return Impl::Fail(error, "Bytecode exceeds host limits.");
        Impl next;
        next.Name = string();
        for (size_t n = 0; n < params && okay; ++n)
        {
            Parameter p;
            p.Name = string();
            unsigned type = unsigned(get(1)), flags = unsigned(get(1));
            if (type == 0 || type >= sizeof(WireTypes) / sizeof(*WireTypes) || flags > 7)
                return Impl::Fail(error, "Invalid parameter descriptor.");
            p.Type = WireTypes[type];
            p.Output = flags & 1;
            p.Reference = flags & 2;
            p.ReadOnly = flags & 4;
            next.Params.Add(p);
        }
        for (size_t n = 0; n < count && okay; ++n)
        {
            Impl::Op op;
            unsigned kind = unsigned(get(1));
            op.Count = unsigned(get(1));
            if (!kind || kind > sizeof(WireOps) / sizeof(*WireOps) || op.Count > 3)
                return Impl::Fail(error, "Unknown opcode or operand count.");
            op.Kind = WireOps[kind - 1];
            if (op.Kind == I::Jump)
            {
                if (!op.Count)
                    return Impl::Fail(error, "Malformed branch.");
                op.Target = size_t(get(4));
            }
            const size_t args = op.Kind == I::Jump ? op.Count - 1 : op.Count;
            for (size_t p = 0; p < args && okay; ++p)
            {
                auto& a = op.Args[p];
                a.Kind = Impl::Tag(get(1));
                if (a.Kind == Impl::Tag::Register)
                    a.Index = size_t(get(1));
                else if (a.Kind == Impl::Tag::Parameter)
                    a.Index = size_t(get(2));
                else if (a.Kind == Impl::Tag::Literal)
                {
                    unsigned type = unsigned(get(1));
                    if (!type || type >= sizeof(WireTypes) / sizeof(*WireTypes))
                        return Impl::Fail(error, "Invalid literal type.");
                    a.Value = {get(8), WireTypes[type]};
                }
                else
                    return Impl::Fail(error, "Unknown operand tag.");
            }
            next.Code.Add(op);
        }
        if (!okay || at != size)
            return Impl::Fail(error, "Truncated bytecode or trailing bytes.");
        if (!next.Validate(error))
            return false;
        next.Status = State::Ready;
        *_impl = static_cast<Impl&&>(next);
        return true;
    }
    AutomationProgram::Text AutomationProgram::Disassemble() const
    {
        Text out("asm ");
        out.Append(_impl->Name);
        out.Append("(");
        for (size_t n = 0; n < _impl->Params.Count(); ++n)
        {
            const auto& p = _impl->Params[n];
            if (n)
                out.Append(", ");
            out.Append(p.Output ? "out " : "in ");
            if (p.ReadOnly)
                out.Append("const ");
            out.Append(TypeName(p.Type));
            if (p.Reference)
                out.Append("&");
            out.Append(" ");
            out.Append(p.Name);
        }
        out.Append(")\n{\n");
        for (size_t n = 0; n < _impl->Code.Count(); ++n)
        {
            char text[160];
            snprintf(text, sizeof(text), "__pc_%zu:\n    ", n);
            out.Append(text);
            const auto& op = _impl->Code[n];
            I spelling;
            spelling.Kind = op.Kind;
            for (size_t p = 0; p < op.Count; ++p)
            {
                I::Paramiter arg;
                if (op.Kind == I::Jump && p + 1 == op.Count)
                {
                    snprintf(text, sizeof(text), "__pc_%zu", op.Target);
                    arg.ParamiterText = Text(text);
                }
                else
                {
                    const auto& a = op.Args[p];
                    if (a.Kind == Impl::Tag::Register)
                    {
                        snprintf(text, sizeof(text), "r%zu", a.Index);
                        arg.ParamiterText = Text(text);
                    }
                    else if (a.Kind == Impl::Tag::Parameter)
                        arg.ParamiterText = _impl->Params[a.Index].Name;
                    else
                    {
                        const auto type = a.Value.Type;
                        if (type == Scalar::F32 || type == Scalar::F64 || type == Scalar::F16)
                            snprintf(text,
                                     sizeof(text),
                                     "%.17g%s",
                                     Number(a.Value),
                                     type == Scalar::F32   ? "f"
                                     : type == Scalar::F16 ? "h"
                                                           : "d");
                        else
                        {
                            const char* suffix = type == Scalar::I8    ? "sb"
                                                 : type == Scalar::U8  ? "b"
                                                 : type == Scalar::I16 ? "s"
                                                 : type == Scalar::U16 ? "us"
                                                 : type == Scalar::I64 ? "l"
                                                 : type == Scalar::U64 ? "ul"
                                                 : type == Scalar::U32 ? "u"
                                                                       : "";
                            if (Signed(type))
                                snprintf(
                                    text, sizeof(text), "%lld%s", static_cast<long long>(Integer(a.Value)), suffix);
                            else
                                snprintf(text,
                                         sizeof(text),
                                         "%llu%s",
                                         static_cast<unsigned long long>(a.Value.Bits),
                                         suffix);
                        }
                        arg.ParamiterText = Text(text);
                    }
                }
                spelling.Paramiters.Add(arg);
            }
            out.Append(spelling.Generate());
            out.Append("\n");
        }
        out.Append("}\n");
        return out;
    }
} // namespace VoidScriptRuntime

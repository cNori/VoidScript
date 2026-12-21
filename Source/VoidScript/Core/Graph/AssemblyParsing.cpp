#include "Internal/LoweringBuilder.h"

auto NodeLowerer::Builder::ReadAsm(const NodeDeclaration& node, const Text& instance, AssemblyProgram& output) -> bool
{
    if (node.AssemblyVariables.Count())
        return Fail("Bind assembly variable declarations before lowering: ", node.Name);
    output.Name = node.Name;
    if (node.AssemblyInstructions.Count())
    {
        output.Code = node.AssemblyInstructions;
        for (size_t i = 0; i < output.Code.Count(); ++i)
        {
            AssemblyProgram::Origin origin;
            origin.Node = node.Name;
            origin.Instance = instance;
            output.Origins.Add(origin);
        }
        return CheckAsm(node, output);
    }
    const auto text = node.Generate();
    auto tokens = Tokenizer::Tokenize(text);
    bool directives = false;
    for (const auto& token : tokens)
        if (token.text.Equals(Text("#")))
            directives = true;
    if (directives)
    {
        AssemblyPreprocessor::Constants constants;
        if (&node == &_root)
            constants = _constants;
        else
            for (size_t i = 0; i < node.Fields.Count(); ++i)
            {
                const auto* pin = node.GetField(i);
                const auto shape = pin->DeclaredType.ArrayShape;
                if (shape.Length() > 2 && shape[0] == '[' && shape[shape.Length() - 1] == ']')
                {
                    size_t count = 0;
                    bool numeric = true;
                    for (size_t n = 1; n + 1 < shape.Length(); ++n)
                    {
                        if (!VEUtils::IsDigit(shape[n]) ||
                            count > (SIZE_MAX - static_cast<size_t>(shape[n] - '0')) / 10)
                        {
                            numeric = false;
                            break;
                        }
                        count = count * 10 + static_cast<size_t>(shape[n] - '0');
                    }
                    if (numeric)
                    {
                        AssemblyPreprocessor::Constant constant;
                        constant.Name = pin->Name;
                        constant.Name.Append(".Count");
                        constant.Value = count;
                        constants.Add(constant);
                    }
                }
            }
        auto expanded = AssemblyPreprocessor::Expand(tokens, constants);
        if (!expanded.Success)
            return Fail("ASM preprocessing failed: ", expanded.Error);
        tokens = static_cast<decltype(tokens)&&>(expanded.Expanded);
    }
    int round = 0, square = 0, braces = 0;
    bool body = false, meaningful = false;
    Text statement;
    size_t line = 0;
    for (const auto& token : tokens)
    {
        const char ch = token.kind == Tokenizer::Token::ControlChar && token.text.Length() == 1 ? token.text[0] : '\0';
        if (!body)
        {
            if (ch == '[')
                ++square;
            else if (ch == ']')
                --square;
            else if (!square && ch == '(')
                ++round;
            else if (!square && ch == ')')
                --round;
            else if (!square && !round && ch == '{')
            {
                body = true;
                braces = 1;
            }
            continue;
        }
        if (ch == '{')
            ++braces;
        if (ch == '}' && --braces == 0)
        {
            if (meaningful)
                return Fail("Unterminated ASM statement in ", node.Name);
            break;
        }
        if (!meaningful && !token.IsTrivia())
        {
            line = static_cast<size_t>(token.line) + 1;
            _cursorPosition = {&node, line, static_cast<size_t>(token.col) + 1};
        }
        statement.Append(token.text.CStr(), token.text.Length());
        meaningful = meaningful || !token.IsTrivia();
        if (ch == '[')
            ++square;
        else if (ch == ']')
            --square;
        else if (ch == '(')
            ++round;
        else if (ch == ')')
            --round;
        if (!round && !square && braces == 1 && (ch == ';' || ch == ':'))
        {
            I op;
            if (!op.TryParshe(statement))
                return Fail("Invalid ASM statement (not a fixed-ISA form): ", statement);
            output.Code.Add(static_cast<I&&>(op));
            AssemblyProgram::Origin origin;
            origin.Node = node.Name;
            origin.Instance = instance;
            origin.Line = line;
            output.Origins.Add(static_cast<AssemblyProgram::Origin&&>(origin));
            statement.Clear();
            meaningful = false;
        }
    }
    if (!body)
        return Fail("ASM declaration has no body: ", node.Name);
    return CheckAsm(node, output);
}

auto NodeLowerer::Builder::CheckAsm(const NodeDeclaration& node, const AssemblyProgram& assembly) -> bool
{
    for (const auto& instruction : assembly.Code)
        if (instruction.Kind == AssemblyInstruction::Store && instruction.Paramiters.Count() == 2 &&
            instruction.Paramiters[1].ParamiterText.Equals(Text("this")))
        {
            const auto* owner = _symbols ? NodeLowerer::FindOwner(*_symbols,node) : _owner;
            TypeInfo builtin;
            if (!owner || owner->GetKind() != IContainer::ContainerKind::Struct ||
                !TypeInfo::TryBuiltin(owner->Name.CStr(),builtin) ||
                !(builtin.IsCoreValue() || builtin.Type == TypeInfo::Kind::Boolean || builtin.Type == TypeInfo::Kind::Pointer))
                return Fail("Only a built-in type implementation may store a register into this.");
        }

    for (size_t i = 0; i < node.Fields.Count(); ++i)
        if (const auto* field = node.GetField(i))
        {
            if (field->Type == VariableDeclaration::Kind::Parameter && AssemblyRegister::HasSyntax(field->Name))
                return Fail("ASM parameter name collides with a register: ", field->Name);
            for (size_t j = 0; j < i; ++j)
                if (const auto* previous = node.GetField(j))
                    if (previous->Name.Equals(field->Name))
                        return Fail("Duplicate ASM parameter: ", field->Name);
        }
    for (const auto& instruction : assembly.Code)
    {
        auto copy = instruction;
        unsigned long long minimum = 0, maximum = 0;
        if (!copy.GetExpectedParamiterCount(minimum, maximum) || copy.Paramiters.Count() < minimum ||
            copy.Paramiters.Count() > maximum)
            return Fail("Malformed bound ASM instruction in ", node.Name);
        if (copy.Kind == I::Label)
            for (size_t i = 0; i < node.Fields.Count(); ++i)
                if (const auto* field = node.GetField(i))
                    if (!field->DeclaredType.Name.Equals(Text("exec")) &&
                        field->Name.Equals(copy.Paramiters[0].ParamiterText))
                        return Fail("Bind ambiguous label/parameter name before lowering: ", field->Name);
    }
    return true;
}

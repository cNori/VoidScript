#include "Internal/LoweringSupport.h"
namespace VoidScriptLoweringDetail
{

    auto Immediate(const Text& text) -> bool
    {
        const auto tokens = Tokenizer::Tokenize(text);
        decltype(Tokenizer::Tokenize(text)) meaningful;
        for (const auto& token : tokens)
            if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                meaningful.Add(token);
        size_t number = 0;
        if (meaningful.Count() && (meaningful[0].text.Equals(Text("-")) || meaningful[0].text.Equals(Text("+"))))
            number = 1;
        if (number < meaningful.Count() && meaningful[number].kind == Tokenizer::Token::Number)
        {
            if (meaningful.Count() == number + 1)
                return true;
            // Tokenizer retains numeric suffixes (and 0x payloads) as identifiers.
            if (meaningful.Count() == number + 2 && meaningful[number + 1].kind == Tokenizer::Token::Identifier)
                return true;
            if (meaningful.Count() == number + 3 && meaningful[number + 1].text.Equals(Text(".")) &&
                meaningful[number + 2].kind == Tokenizer::Token::Number)
                return true;
        }
        if (meaningful.Count() == 1)
            return meaningful[0].kind == Tokenizer::Token::Number || meaningful[0].kind == Tokenizer::Token::String ||
                   meaningful[0].kind == Tokenizer::Token::Character || meaningful[0].text.Equals(Text("true")) ||
                   meaningful[0].text.Equals(Text("false")) || meaningful[0].text.Equals(Text("null"));
        if (meaningful.Count() == 2)
            return ((meaningful[0].text.Equals(Text("-")) || meaningful[0].text.Equals(Text("+"))) &&
                    meaningful[1].kind == Tokenizer::Token::Number) ||
                   ((meaningful[0].text.Equals(Text("u")) || meaningful[0].text.Equals(Text("u8"))) &&
                    (meaningful[1].kind == Tokenizer::Token::String ||
                     meaningful[1].kind == Tokenizer::Token::Character));
        return false;
    }

    auto QualifiedContainer(const Source* source, const IContainer& target) -> Text
    {
        Text name;
        if (source && FunctionLookup::CachedQualified(*source, target, name))
            return name;
        return DeclarationNames::Qualified(source, target);
    }

    auto NumberName(const char* prefix, size_t number) -> Text
    {
        char buffer[48];
        snprintf(buffer, sizeof(buffer), "%llu", static_cast<unsigned long long>(number));
        Text result(prefix);
        result.Append(buffer);
        return result;
    }

    auto Tokens(const decltype(VariableDeclaration().TypeTokens)& tokens) -> Text
    {
        Text result;
        for (const auto& token : tokens)
            result.Append(token.text.CStr(), token.text.Length());
        return result;
    }

    auto ValidationPosition(const NodeDeclaration& declaration,
                            const AssemblyProgram& program,
                            const AssemblyValidator::Diagnostic& diagnostic) -> NodeLowerer::ErrorPosition
    {
        NodeLowerer::ErrorPosition position{&declaration, diagnostic.Source.Line ? diagnostic.Source.Line : 1, 1};
        if (diagnostic.Instruction >= program.Code.Count())
            return position;
        auto op = program.Code[diagnostic.Instruction];
        auto generated = op.Generate();
        size_t end = 0;
        while (end < generated.Length() && generated[end] != ' ' && generated[end] != ';' && generated[end] != ':')
            ++end;
        const auto mnemonic = generated.Substring(0, end);
        size_t occurrence = 0;
        for (size_t n = 0; n < diagnostic.Instruction && n < program.Origins.Count(); ++n)
            if (program.Origins[n].Line == diagnostic.Source.Line && program.Code[n].Kind == op.Kind)
                ++occurrence;
        const auto tokens = Tokenizer::Tokenize(declaration.Generate());
        for (size_t n = 0; n < tokens.Count(); ++n)
        {
            if (static_cast<size_t>(tokens[n].line) + 1 != position.Line || !tokens[n].text.Equals(mnemonic))
                continue;
            if (occurrence)
            {
                --occurrence;
                continue;
            }
            position.Column = static_cast<size_t>(tokens[n].col) + 1;
            size_t operand = 0;
            int square = 0, round = 0;
            for (size_t p = n + 1; p < tokens.Count(); ++p)
            {
                const auto& token = tokens[p];
                if (token.IsTrivia())
                    continue;
                if (token.text.Equals(decltype(mnemonic)(";")))
                    break;
                if (operand == diagnostic.Operand)
                {
                    position.Line = static_cast<size_t>(token.line) + 1;
                    position.Column = static_cast<size_t>(token.col) + 1;
                    return position;
                }
                if (token.text.Equals(decltype(mnemonic)("[")))
                    ++square;
                else if (token.text.Equals(decltype(mnemonic)("]")))
                    --square;
                else if (token.text.Equals(decltype(mnemonic)("(")))
                    ++round;
                else if (token.text.Equals(decltype(mnemonic)(")")))
                    --round;
                else if (!square && !round && token.text.Equals(decltype(mnemonic)(",")))
                    ++operand;
            }
            break;
        }
        return position;
    }

    auto CName(const Text& name) -> Text
    {
        Text result;
        for (size_t i = 0; i < name.Length(); ++i)
        {
            const char ch = VEUtils::IsLetterOrDigit(name[i]) || name[i] == '_' ? name[i] : '_';
            result.Append(&ch, 1);
        }
        return result;
    }

    auto TypeName(const TypeInfo& type) -> Text
    {
        Text result;
        if (type.IsLiteralType && (type.Name.Length() < 6 || !type.Name.Substring(0, 6).Equals(Text("const_"))))
            result.Append("const_");
        result.Append(type.Name);
        result.Append(type.ArrayShape.CStr());
        return result;
    }

    auto AppendGlobalField(Text& output, const AssemblyProgram::Field& field) -> void
    {
        const auto* declaration = field.Declaration;
        if (declaration)
        {
            for (const auto& comment : declaration->DocumentationComments)
            {
                output.Append(comment.text.CStr());
                output.Append("\n");
            }
            for (const auto& attribute : declaration->Attributes)
                for (const auto& token : attribute.Tokens)
                    output.Append(token.text.CStr());
        }
        if (field.IsReadOnly)
            output.Append("const ");
        output.Append(TypeName(field.Type).CStr());
        if (declaration && declaration->IsReference)
            output.Append("&");
        output.Append(" ");
        output.Append(field.Name.CStr());
        if (declaration && declaration->HasDefault && declaration->Default)
        {
            output.Append(" = ");
            output.Append(Tokens(declaration->Default->Tokens).CStr());
        }
        output.Append(";\n");
    }

} // namespace VoidScriptLoweringDetail

#include "Containers.h"
#include "../../Diagnostic.h"

void NodeInstance::Bind(NodeDeclaration* declaration)
{
    if (Node != declaration)
    {
        Pins.Clear();
        OriginalDeclaration = nullptr;
    }
    Node = declaration;
    RefreshPins();
}

void NodeInstance::RefreshPins()
{
    VEUtils::Array<PinInstance> updated;
    if (Node)
    {
        updated.Reserve(Node->Pins.Count());
        for (size_t i = 0; i < Node->Pins.Count(); ++i)
        {
            const auto& parameter = Node->Pins[i];
            if (!parameter)
                continue;
            PinInstance pin;
            pin.Declaration = parameter;
            for (size_t j = 0; j < Pins.Count(); ++j)
            {
                if (Pins[j].Declaration.Get() == parameter.Get())
                {
                    pin.Attributes = static_cast<decltype(pin.Attributes)&&>(Pins[j].Attributes);
                    pin.Expression = static_cast<decltype(pin.Expression)&&>(Pins[j].Expression);
                    if (Node->GetPin(i)->DeclaredType.IsWildcard() && Pins[j].Wildcard.ValueType.Name.Length())
                    {
                        pin.Wildcard.Pin = Node->GetPin(i)->Name;
                        WildcardBinding::Resolve(
                            Node->GetPin(i)->DeclaredType, Pins[j].Wildcard.ValueType, pin.Wildcard);
                    }
                    pin.HasArrayCount = Pins[j].HasArrayCount;
                    pin.ArrayCount = Pins[j].ArrayCount;
                    break;
                }
            }
            updated.Add(static_cast<PinInstance&&>(pin));
        }
    }
    Pins = static_cast<decltype(Pins)&&>(updated);
}

namespace
{
    using Text = decltype(Source::Line().Raw);
    bool Identifier(const Text& name, bool qualified)
    {
        bool first = true;
        for (size_t i = 0; i < name.Length(); ++i)
        {
            const char ch = name[i];
            if (qualified && ch == '.' && !first)
            {
                first = true;
                continue;
            }
            if (!(VEUtils::IsLetter(ch) || ch == '_' || (!first && VEUtils::IsDigit(ch))))
                return false;
            first = false;
        }
        return !first;
    }
    bool SameSyntax(const Text& a, const Text& b)
    {
        const auto left = Tokenizer::Tokenize(a), right = Tokenizer::Tokenize(b);
        size_t i = 0, j = 0;
        for (;;)
        {
            while (i < left.Count() && left[i].IsTrivia())
                ++i;
            while (j < right.Count() && right[j].IsTrivia())
                ++j;
            if (i == left.Count() || j == right.Count())
                return i == left.Count() && j == right.Count();
            if (left[i].kind != right[j].kind || !left[i].text.Equals(right[j].text))
                return false;
            ++i;
            ++j;
        }
    }
    const char* AccessName(VariableDeclaration::Access access)
    {
        using A = VariableDeclaration::Access;
        return access == A::Public      ? "public "
               : access == A::Private   ? "private "
               : access == A::Protected ? "protected "
               : access == A::Internal  ? "internal "
                                        : "";
    }
    template <typename Sections> void WriteAttributes(Text& output, const Sections& sections)
    {
        for (const auto& section : sections)
        {
            output.Append("[");
            if (section.TargetName.Length())
            {
                output.Append(section.TargetName.CStr());
                output.Append(": ");
            }
            for (size_t i = 0; i < section.Attributes.Count(); ++i)
            {
                if (i)
                    output.Append(", ");
                const auto& attribute = section.Attributes[i];
                output.Append(attribute.Name.CStr());
                if (attribute.HasArgumentList || attribute.Arguments.Count())
                {
                    output.Append("(");
                    for (const auto& token : attribute.Arguments)
                        output.Append(token.text.CStr(), token.text.Length());
                    output.Append(")");
                }
            }
            output.Append("] ");
        }
    }
} // namespace

bool NodeInstance::TryGenerate(VEUtils::String& output, VEUtils::String& error) const
{
    error.Clear();
    if (!Node)
    {
        error.Assign("Cannot generate an unbound node instance.");
        return false;
    }
    if ((Node->Type == NodeDeclaration::Assembly || Node->Type == NodeDeclaration::Macro) &&
        !Node->HasValidExecutionPins())
    {
        error.Assign("Explicit ASM/macro execution requires both input and output exec pins.");
        return false;
    }
    const auto& call = CallName.Length() ? CallName : Node->Name;
    if (!Identifier(call, true) || (Name.Length() && !Identifier(Name, false)))
    {
        error.Assign("Invalid call or instance name.");
        return false;
    }
    if (Pins.Count() != Node->Pins.Count())
    {
        error.Assign("Instance pins are stale; refresh them before generation.");
        return false;
    }
    Text generated;
    WriteAttributes(generated, this->Attributes);
    if (Name.Length())
    {
        generated.Append("node ");
        generated.Append(Name.CStr());
        generated.Append(" = ");
    }
    generated.Append(call.CStr());
    generated.Append("(");
    size_t inputCount = 0;
    for (size_t i = 0; i < Pins.Count(); ++i)
    {
        const auto& pin = Pins[i];
        const auto* declaration = pin.GetDeclaration();
        if (!declaration || pin.Declaration.Get() != Node->Pins[i].Get())
        {
            error.Assign("Instance pin no longer matches its declaration.");
            return false;
        }
        if (declaration->Flow == VariableDeclaration::Direction::Out)
        {
            if (pin.Attributes.Count() || pin.Expression.Length())
            {
                error.Assign(
                    "Output pin expressions/attributes require output-connection generation, which is not implemented yet.");
                return false;
            }
            continue;
        }
        Text expression = pin.Expression;
        if (!expression.Length() && declaration->HasDefault && declaration->Default)
            for (const auto& token : declaration->Default->Tokens)
                expression.Append(token.text.CStr(), token.text.Length());
        if (!expression.Length())
        {
            error.Assign("Missing input expression: ");
            error.Append(declaration->Name.CStr());
            return false;
        }
        if (inputCount++)
            generated.Append(", ");
        WriteAttributes(generated, pin.Attributes);
        generated.Append(expression.CStr(), expression.Length());
    }
    generated.Append(");");
    output = static_cast<Text&&>(generated);
    return true;
}

void NodeInstance::AppendTo(VEUtils::String& output) const
{
    VEUtils::String generated, error;
    if (TryGenerate(generated, error))
        output.Append(generated.CStr(), generated.Length());
    else
        Diagnostic::Write(error);
}

namespace
{
    // Owns the call instance, not its declaration. Filtering these placements during
    // a subsequent Build prevents appending the same calls repeatedly.
    class GeneratedPlacement : public Source::IAnchor
    {
    };
    class CallPlacement : public GeneratedPlacement
    {
        NodeDeclaration::Instance _instance;

    public:
        explicit CallPlacement(const NodeDeclaration::Instance& instance) : _instance(instance) {}
        void AppendTo(Text& output) const override
        {
            if (!_instance)
                return;
            output.Append("    ");
            _instance->AppendTo(output);
            output.Append("\n");
        }
    };

    class LocalPlacement : public GeneratedPlacement
    {
        Text _text;

    public:
        explicit LocalPlacement(const Text& text) : _text(text) {}
        void AppendTo(Text& output) const override
        {
            output.Append(_text.CStr(), _text.Length());
        }
    };

    template <typename Variable> bool WriteVariable(Text& output, const Variable& variable, bool parameter)
    {
        WriteAttributes(output, variable.Attributes);
        if (parameter)
        {
            if (variable.Flow == VariableDeclaration::Direction::In)
                output.Append("in ");
            else if (variable.Flow == VariableDeclaration::Direction::Out)
                output.Append("out ");
            else
                return false;
        }
        if (variable.IsConst)
            output.Append("const ");
        if (variable.TypeTokens.Count())
            for (const auto& token : variable.TypeTokens)
                output.Append(token.text.CStr(), token.text.Length());
        else if (variable.DeclaredType.Format)
            output.Append(variable.DeclaredType.Format->SourceText);
        else if (variable.DeclaredType.Name.Length())
            output.Append(variable.DeclaredType.Name.CStr());
        else
            return false;
        if (variable.ArrayShape.Count())
            for (const auto& token : variable.ArrayShape)
                output.Append(token.text.CStr(), token.text.Length());
        else if (!variable.DeclaredType.Format)
            output.Append(variable.DeclaredType.ArrayShape.CStr());
        if (variable.IsReference)
            output.Append("&");
        if (!Identifier(variable.Name, false))
            return false;
        output.Append(" ");
        output.Append(variable.Name.CStr());
        if (variable.HasDefault)
        {
            if (!variable.Default || !variable.Default->Tokens.Count())
                return false;
            output.Append(" = ");
            for (const auto& token : variable.Default->Tokens)
                output.Append(token.text.CStr(), token.text.Length());
        }
        return true;
    }
} // namespace

void NodeDeclaration::Build()
{
    // Validate before replacing source. A failed build leaves the old lines intact.
    VEUtils::String generated, error;
    if ((Type == Assembly || Type == Macro) && !HasValidExecutionPins())
    {
        error.Assign(
            "Explicit ASM/macro execution requires both input and output exec pins; no automatic execute/then pins are added.");
        Diagnostic::Write(error);
        return;
    }
    if (!Identifier(Name, false))
    {
        error.Assign("Cannot build a node with an invalid name.");
        Diagnostic::Write(error);
        return;
    }
    for (const auto& instance : Instances)
        if (instance && !instance->TryGenerate(generated, error))
        {
            Diagnostic::Write(error);
            return;
        }

    Source::LineArray original;
    for (const auto& line : GetLines())
        if (line.Type != Source::Line::TypeKind::AnchorReference ||
            !dynamic_cast<GeneratedPlacement*>(line.Reference.Get()))
            original.Add(line);
    Source::IAnchor preserved(original);
    const auto raw = preserved.Generate();
    const auto tokens = Tokenizer::Tokenize(raw);
    size_t position = 0, bodyStart = raw.Length(), bodyEnd = raw.Length(), signatureEnd = 0, triviaEnd = 0;
    int square = 0, round = 0, braces = 0;
    bool leading = true, seenSignature = false;
    for (const auto& token : tokens)
    {
        const auto first = position;
        position += token.text.Length();
        if (leading && token.IsTrivia())
            triviaEnd = position;
        else if (token.kind != Tokenizer::Token::EndOfFile)
            leading = false;
        if (token.kind != Tokenizer::Token::ControlChar)
            continue;
        const char ch = token.text.Length() == 1 ? token.text[0] : '\0';
        if (bodyStart != raw.Length())
        {
            if (ch == '{')
                ++braces;
            else if (ch == '}' && --braces == 0)
            {
                bodyEnd = first;
                break;
            }
            continue;
        }
        if (ch == '[')
            ++square;
        else if (ch == ']')
            --square;
        else if (!square)
        {
            if (ch == '(')
                ++round;
            else if (ch == ')' && --round == 0)
            {
                signatureEnd = position;
                seenSignature = true;
            }
            else if (ch == '{' && !round)
            {
                bodyStart = first;
                braces = 1;
            }
            else if (ch == ';' && !round && (seenSignature || Accessor != AccessorKind::None))
            {
                bodyEnd = first;
                break;
            }
        }
    }
    VEUtils::String header = raw.Substring(0, triviaEnd);
    WriteAttributes(header, Attributes);
    if (HasExplicitAccessibility)
        header.Append(AccessName(Accessibility));
    if (Accessor != AccessorKind::None)
        header.Append(Accessor == AccessorKind::Get ? "get" : "set");
    else
    {
        header.Append(Type == Assembly ? "asm " : Type == Macro ? "macro " : Type == Event ? "event " : "node ");
        header.Append(Name.CStr());
        header.Append("(");
        for (size_t i = 0; i < Pins.Count(); ++i)
        {
            const auto* pin = GetPin(i);
            if (i)
                header.Append(", ");
            if (!pin || !WriteVariable(header, *pin, true))
            {
                error.Assign("Cannot build invalid node parameter metadata.");
                Diagnostic::Write(error);
                return;
            }
        }
        header.Append(")");
    }
    const size_t headerEnd = bodyStart < raw.Length() ? bodyStart : bodyEnd;
    if (seenSignature && headerEnd >= signatureEnd && headerEnd <= raw.Length())
        header.Append(raw.CStr() + signatureEnd, headerEnd - signatureEnd);
    else if (Type != Event)
        header.Append(" ");
    // Keep original signature trivia/layout when metadata still describes the
    // same syntax. A no-op build must not collapse multiline parameters/comments.
    if (headerEnd < raw.Length())
    {
        const auto oldHeader = raw.Substring(0, headerEnd);
        if (SameSyntax(header, oldHeader))
            header = oldHeader;
    }

    Source::LineArray rebuilt;
    Source::Line line;
    if ((Type == Event || IsAutomaticAccessor) && bodyStart == raw.Length())
    {
        if (Instances.Count() || Locals.Count())
        {
            error.Assign("A bodyless declaration cannot contain instances or locals.");
            Diagnostic::Write(error);
            return;
        }
        header.Append(";");
        if (bodyEnd < raw.Length())
            header.Append(raw.CStr() + bodyEnd + 1, raw.Length() - bodyEnd - 1);
        line.Raw = static_cast<VEUtils::String&&>(header);
        rebuilt.Add(static_cast<Source::Line&&>(line));
        SetLines(static_cast<Source::LineArray&&>(rebuilt));
        return;
    }
    header.Append("{");
    if (bodyStart < bodyEnd && bodyEnd < raw.Length())
        header.Append(raw.CStr() + bodyStart + 1, bodyEnd - bodyStart - 1);
    if ((Instances.Count() || Locals.Count()) && header[header.Length() - 1] != '\n')
        header.Append("\n");
    VEUtils::String locals;
    if (Locals.Count())
    {
        // Parsed local blocks are already retained in the source body. Locals is
        // for manually created declarations until source binding is implemented.
        locals.Append("    local {\n");
        for (const auto& local : Locals)
        {
            locals.Append("        ");
            if (!WriteVariable(locals, local, false))
            {
                error.Assign("Cannot build invalid local metadata.");
                Diagnostic::Write(error);
                return;
            }
            locals.Append(";\n");
        }
        locals.Append("    }\n");
    }
    line.Raw = static_cast<VEUtils::String&&>(header);
    rebuilt.Add(static_cast<Source::Line&&>(line));
    if (locals.Length())
        rebuilt.Add(Source::Line::Placement(Source::MakeAnchor<LocalPlacement>(locals)));
    for (const auto& instance : Instances)
        if (instance)
            rebuilt.Add(Source::Line::Placement(Source::MakeAnchor<CallPlacement>(instance)));
    Source::Line ending;
    ending.Raw.Assign("}");
    if (bodyEnd < raw.Length() && bodyStart < raw.Length())
        ending.Raw.Append(raw.CStr() + bodyEnd + 1, raw.Length() - bodyEnd - 1);
    rebuilt.Add(static_cast<Source::Line&&>(ending));
    SetLines(static_cast<Source::LineArray&&>(rebuilt));
}

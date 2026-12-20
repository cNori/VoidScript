#include "SourceModel.h"
#include "../Graph/Names.h"

#include "../../Diagnostic.h"
#include <string.h>
#include <stdlib.h>
#include <errno.h>
using Text = SourceModel::Text;
template <class T> using Array = SourceModel::Array<T>;
namespace
{
    using Token = Tokenizer::Token;
    Array<Token> Significant(const VariableDeclaration::Value& value)
    {
        Array<Token> tokens;
        for (const auto& token : value.Tokens)
            if (!token.IsTrivia() && token.kind != Token::EndOfFile)
                tokens.Add(token);
        return tokens;
    }
    bool Fail(Text& error, const char* message)
    {
        error = Text(message);
        return false;
    }
    void Utf8(Text& out, uint32_t ch)
    {
        char bytes[4];
        size_t count = 0;
        if (ch <= 0x7f)
            bytes[count++] = char(ch);
        else if (ch <= 0x7ff)
        {
            bytes[count++] = char(0xc0 | (ch >> 6));
            bytes[count++] = char(0x80 | (ch & 63));
        }
        else if (ch <= 0xffff)
        {
            bytes[count++] = char(0xe0 | (ch >> 12));
            bytes[count++] = char(0x80 | ((ch >> 6) & 63));
            bytes[count++] = char(0x80 | (ch & 63));
        }
        else
        {
            bytes[count++] = char(0xf0 | (ch >> 18));
            bytes[count++] = char(0x80 | ((ch >> 12) & 63));
            bytes[count++] = char(0x80 | ((ch >> 6) & 63));
            bytes[count++] = char(0x80 | (ch & 63));
        }
        out.Append(bytes, count);
    }
    bool String(const Array<Token>& tokens, size_t first, size_t end, Text& out, Text& error)
    {
        if (first < end && tokens[first].kind == Token::Identifier)
        {
            const auto& prefix = tokens[first++].text;
            if (!prefix.Equals(Text("u8")) && !prefix.Equals(Text("u")) && !prefix.Equals(Text("U")) &&
                !prefix.Equals(Text("L")))
                return Fail(error, "Expected a string literal.");
        }
        if (end - first != 1 || tokens[first].kind != Token::String)
            return Fail(error, "Expected a single constant string literal.");
        const auto& raw = tokens[first].text;
        out.Clear();
        for (size_t n = 1; n + 1 < raw.Length(); ++n)
        {
            char ch = raw[n];
            if (ch != '\\')
            {
                if (!ch)
                    return Fail(error, "Settings strings cannot contain NUL.");
                out.Append(&ch, 1);
                continue;
            }
            if (++n + 1 >= raw.Length())
                return Fail(error, "Incomplete string escape.");
            ch = raw[n];
            switch (ch)
            {
            case '\\':
            case '"':
            case '\'':
            case '?':
                out.Append(&ch, 1);
                break;
            case 'n':
                out.Append("\n");
                break;
            case 'r':
                out.Append("\r");
                break;
            case 't':
                out.Append("\t");
                break;
            case 'a':
                out.Append("\a");
                break;
            case 'b':
                out.Append("\b");
                break;
            case 'f':
                out.Append("\f");
                break;
            case 'v':
                out.Append("\v");
                break;
            case 'u':
            case 'U':
            case 'x':
            {
                size_t digits = ch == 'u' ? 4 : ch == 'U' ? 8 : 0, read = 0;
                uint32_t code = 0;
                while (n + 2 < raw.Length() && (!digits || read < digits))
                {
                    char c = raw[n + 1];
                    int d = c >= '0' && c <= '9'   ? c - '0'
                            : c >= 'a' && c <= 'f' ? c - 'a' + 10
                            : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                   : -1;
                    if (d < 0)
                        break;
                    if (code > 0x10ffffu / 16)
                        return Fail(error, "String escape out of range.");
                    code = code * 16 + uint32_t(d);
                    ++n;
                    ++read;
                }
                if (!read || (digits && read != digits) || !code || code > 0x10ffffu ||
                    (code >= 0xd800u && code <= 0xdfffu))
                    return Fail(error, "Invalid Unicode string escape.");
                Utf8(out, code);
                break;
            }
            default:
                if (ch >= '0' && ch <= '7')
                {
                    unsigned code = unsigned(ch - '0');
                    for (int read = 1; read < 3 && n + 2 < raw.Length() && raw[n + 1] >= '0' && raw[n + 1] <= '7';
                         ++read)
                        code = code * 8 + unsigned(raw[++n] - '0');
                    if (!code || code > 255)
                        return Fail(error, "Invalid byte escape.");
                    char byte = char(code);
                    out.Append(&byte, 1);
                }
                else
                    return Fail(error, "Invalid string escape.");
            }
        }
        return true;
    }
} // namespace
bool SourceModel::ReadString(const Value& value, Text& result, Text& error)
{
    auto tokens = Significant(value);
    return String(tokens, 0, tokens.Count(), result, error);
}
bool SourceModel::ReadBoolean(const Value& value, bool& result, Text& error)
{
    auto tokens = Significant(value);
    if (tokens.Count() != 1 || (!tokens[0].text.Equals(Text("true")) && !tokens[0].text.Equals(Text("false"))))
        return Fail(error, "Expected true or false.");
    result = tokens[0].text.Equals(Text("true"));
    return true;
}
bool SourceModel::ReadUnsigned(const Value& value, uint64_t& result, Text& error)
{
    auto tokens = Significant(value);
    if (tokens.Count() != 1 || tokens[0].kind != Token::Number)
        return Fail(error, "Expected an unsigned integer literal.");
    const auto& raw = tokens[0].text;
    if (raw.IsEmpty() || raw[0] == '-')
        return Fail(error, "Expected an unsigned integer literal.");
    char* end = nullptr;
    errno = 0;
    unsigned long long number = strtoull(raw.CStr(), &end, 0);
    if (errno || end == raw.CStr())
        return Fail(error, "Unsigned integer literal out of range.");
    Text suffix(end);
    for (size_t n = 0; n < suffix.Length(); ++n)
        if (suffix[n] >= 'A' && suffix[n] <= 'Z')
            suffix[n] = char(suffix[n] - 'A' + 'a');
    if (!suffix.IsEmpty() && !suffix.Equals(Text("u")) && !suffix.Equals(Text("l")) && !suffix.Equals(Text("ul")) &&
        !suffix.Equals(Text("lu")) && !suffix.Equals(Text("ll")) && !suffix.Equals(Text("ull")) &&
        !suffix.Equals(Text("llu")))
        return Fail(error, "Invalid integer literal suffix.");
    result = uint64_t(number);
    return true;
}
IContainer* SourceModel::FindContainer(Source& source, const Text& name)
{
    IContainer* result = nullptr;
    size_t count = 0;
    const bool qualified = strchr(name.CStr(), '.') != nullptr;
    const auto visit = [&](auto&& self, const Source::Anchor& anchor, const Text& prefix) -> void
    {
        auto* value = dynamic_cast<IContainer*>(anchor.Get());
        if (!value)
            return;
        const auto full = DeclarationNames::Qualify(*value, prefix);
        if (full.Equals(name) || (!qualified && value->Name.Equals(name)))
        {
            result = value;
            ++count;
        }
        for (const auto& child : value->Declarations)
            self(self, child, full);
    };
    for (const auto& anchor : source.Anchors)
        visit(visit, anchor, Text());
    return count == 1 ? result : nullptr;
}
VariableDeclaration* SourceModel::FindField(IContainer& container, const Text& name)
{
    for (size_t n = 0; n < container.Fields.Count(); ++n)
        if (container.GetField(n)->Name.Equals(name))
            return container.GetField(n);
    return nullptr;
}
bool SourceModel::Create(const Text& declaration, Source::Anchor& result, Text& error)
{
    Source source;
    size_t first = Diagnostic::Count();
    source.Parshe(declaration);
    if (source.HasErrors())
    {
        error = Text("Invalid declaration");
        for (size_t n = first; n < Diagnostic::Count(); ++n)
        {
            error.Append("\n");
            error.Append(Diagnostic::Get(n));
        }
        return false;
    }
    Source::Anchor found;
    for (const auto& anchor : source.Anchors)
        if (dynamic_cast<IContainer*>(anchor.Get()))
        {
            if (found)
                return Fail(error, "Expected one declaration.");
            found = anchor;
        }
    if (!found)
        return Fail(error, "Expected a container declaration.");
    result = found;
    return true;
}
bool SourceModel::CreateMember(const Text& declaration, Source::Anchor& result, Text& error)
{
    Text wrapper("graph __MemberEdit {\n");
    wrapper.Append(declaration);
    wrapper.Append("\n}");
    Source::Anchor container;
    if (!Create(wrapper, container, error))
        return false;
    auto* parsed = static_cast<IContainer*>(container.Get());
    if (parsed->Members.Count() != 1)
        return Fail(error, "Expected one member declaration.");
    result = parsed->Members[0];
    return true;
}
bool SourceModel::AddRoot(Source& source, const Text& declaration, Text& error)
{
    Source added;
    added.Parshe(declaration);
    if (added.HasErrors())
        return Fail(error, "Invalid root declaration.");
    Source::Anchor anchor;
    for (const auto& item : added.Anchors)
        if (dynamic_cast<IContainer*>(item.Get()))
        {
            if (anchor)
                return Fail(error, "Expected one root declaration.");
            anchor = item;
        }
    if (!anchor)
        return Fail(error, "Expected one root declaration.");
    if (!source.FileNamespace.IsEmpty() &&
        (!added.FileNamespace.IsEmpty() || static_cast<IContainer*>(anchor.Get())->HasLexicalNamespace))
        return Fail(error, "Do not add namespace directives to a file-scoped namespace; add the declaration directly.");
    auto* value = static_cast<IContainer*>(anchor.Get());
    if (!value->HasLexicalNamespace && !source.FileNamespace.IsEmpty())
    {
        value->HasLexicalNamespace = true;
        value->LexicalNamespace = source.FileNamespace;
    }
    for (const auto& imported : source.FileUsings)
        DeclarationNames::Add(value->LexicalUsings, imported);
    const auto qualified = DeclarationNames::Qualify(*value, Text());
    for (const auto& existing : source.Anchors)
        if (const auto* old = dynamic_cast<const IContainer*>(existing.Get()))
            if (DeclarationNames::Qualify(*old, Text()).Equals(qualified))
                return Fail(error, "Duplicate root declaration name.");
    // A separating physical newline is itself a source segment.
    if (source.Anchors.Count())
    {
        auto text = Source::MakeAnchor<Source::FileSegment>();
        Source::Line line;
        line.Raw = Text("\n");
        text->GetLines().Add(line);
        source.Anchors.Add(text);
    }
    for (const auto& item : added.Anchors)
        source.Anchors.Add(item);
    return true;
}
bool SourceModel::AddMember(IContainer& container, const Text& declaration, Text& error)
{
    Text raw = container.Generate();
    auto tokens = Tokenizer::Tokenize(raw);
    size_t offset = 0, close = raw.Length();
    for (const auto& token : tokens)
    {
        if (token.kind == Tokenizer::Token::ControlChar && token.text.Equals(Text("}")))
            close = offset;
        offset += token.text.Length();
    }
    if (close == raw.Length())
        return Fail(error, "Container has no closing body.");
    Text changed = raw.Substring(0, close);
    changed.Append("\n");
    changed.Append(declaration);
    changed.Append("\n");
    changed.Append(raw.Substring(close));
    Source::Anchor candidate;
    if (!Create(changed, candidate, error))
        return false;
    auto* parsed = dynamic_cast<IContainer*>(candidate.Get());
    if (!parsed || parsed->GetKind() != container.GetKind())
        return Fail(error, "Container kind changed.");
    container.SetLines(parsed->GetLines());
    container.Parshe();
    return !container.HasErrors();
}
bool SourceModel::SetInitializer(VariableDeclaration& field, const Text& initializer, Text& error)
{
    error.Clear();
    if (field.Type == VariableDeclaration::Kind::Property)
        return Fail(error, "Properties use getter/setter declarations, not a field initializer.");
    auto input = Tokenizer::Tokenize(initializer);
    for (const auto& token : input)
        if (token.kind == Tokenizer::Token::ControlChar && token.text.Equals(Text(";")))
            return Fail(error, "Initializer cannot contain a declaration terminator.");
    Text raw = field.Generate();
    auto tokens = Tokenizer::Tokenize(raw);
    size_t offset = 0, equal = raw.Length(), semi = raw.Length();
    int depth = 0;
    for (const auto& token : tokens)
    {
        if (token.kind == Tokenizer::Token::ControlChar)
        {
            if (token.text.Equals(Text("[")) || token.text.Equals(Text("(")) || token.text.Equals(Text("{")))
                ++depth;
            if (token.text.Equals(Text("]")) || token.text.Equals(Text(")")) || token.text.Equals(Text("}")))
                --depth;
            if (!depth && token.text.Equals(Text("=")) && equal == raw.Length())
                equal = offset;
            if (!depth && (token.text.Equals(Text(";")) || ((field.Type == VariableDeclaration::Kind::EnumValue ||
                                                             field.Type == VariableDeclaration::Kind::Parameter) &&
                                                            token.text.Equals(Text(",")))))
            {
                semi = offset;
                break;
            }
        }
        offset += token.text.Length();
    }
    if (semi == raw.Length() && field.Type != VariableDeclaration::Kind::EnumValue &&
        field.Type != VariableDeclaration::Kind::Parameter)
        return Fail(error, "Field has no declaration terminator.");
    Text changed = raw.Substring(0, equal == raw.Length() ? semi : equal);
    changed.Append(equal == raw.Length() ? " =" : "=");
    if (initializer.IsEmpty() || (initializer[0] != '\n' && initializer[0] != '\r'))
        changed.Append(" ");
    changed.Append(initializer);
    changed.Append(raw.Substring(semi));
    Text wrapper;
    const bool parameter = field.Type == VariableDeclaration::Kind::Parameter,
               enumeration = field.Type == VariableDeclaration::Kind::EnumValue,
               local = field.Type == VariableDeclaration::Kind::Local;
    if (parameter)
    {
        wrapper = Text("node __FieldEdit(");
        wrapper.Append(changed);
        wrapper.Append(") {}\n");
    }
    else if (enumeration)
    {
        wrapper = Text("enum __FieldEdit {\n");
        wrapper.Append(changed);
        wrapper.Append("\n}\n");
    }
    else if (local)
    {
        wrapper = Text("node __FieldEdit() { local {\n");
        wrapper.Append(changed);
        wrapper.Append("\n} }\n");
    }
    else
    {
        wrapper = Text("library __FieldEdit {\n");
        wrapper.Append(changed);
        wrapper.Append("\n}\n");
    }
    Source::Anchor candidate;
    if (!Create(wrapper, candidate, error))
        return false;
    auto* container = static_cast<IContainer*>(candidate.Get());
    VariableDeclaration* parsed = nullptr;
    if (local)
    {
        auto* node = static_cast<NodeDeclaration*>(container);
        if (node->Locals.Count() == 1)
            parsed = &node->Locals[0];
    }
    else if (container->Fields.Count() == 1 && !container->Declarations.Count() && !container->Properties.Count())
        parsed = container->GetField(0);
    if (!parsed)
        return Fail(error, "Expected one field.");
    if (!parsed->Name.Equals(field.Name))
        return Fail(error, "Initializer changed the field name.");
    Source::LineArray lines;
    size_t first = 0;
    for (size_t at = 0; at < changed.Length(); ++at)
        if (changed[at] == '\r' || changed[at] == '\n')
        {
            Source::Line line;
            line.Raw = changed.Substring(first, at - first);
            if (changed[at] == '\r' && at + 1 < changed.Length() && changed[at + 1] == '\n')
            {
                line.Ending = Source::Line::EndingKind::CRLF;
                ++at;
            }
            else
                line.Ending = changed[at] == '\r' ? Source::Line::EndingKind::CR : Source::Line::EndingKind::LF;
            line.Tokenizere();
            lines.Add(static_cast<Source::Line&&>(line));
            first = at + 1;
        }
    if (first < changed.Length())
    {
        Source::Line line;
        line.Raw = changed.Substring(first);
        line.Tokenizere();
        lines.Add(static_cast<Source::Line&&>(line));
    }
    field.Default = parsed->Default;
    field.HasDefault = parsed->HasDefault;
    field.SetLines(static_cast<Source::LineArray&&>(lines));
    return true;
}
bool SourceModel::FormatArrayInitializer(
    const Text& input, Text& output, Text& error, const ArrayFormat& format, const Text& indent, const Text& newline)
{
    error.Clear();
    if (format.Mode == ArrayLayout::Preserve)
    {
        output = input;
        return true;
    }
    if (!format.ElementsPerLine)
        return Fail(error, "Array ElementsPerLine must be greater than zero.");
    auto tokens = Tokenizer::Tokenize(input);
    size_t first = 0, last = tokens.Count();
    while (first < last && (tokens[first].IsTrivia() || tokens[first].kind == Token::EndOfFile))
        ++first;
    while (last > first && (tokens[last - 1].IsTrivia() || tokens[last - 1].kind == Token::EndOfFile))
        --last;
    if (first == last || !tokens[first].text.Equals(Text("[")) || !tokens[last - 1].text.Equals(Text("]")))
        return Fail(error, "Expected an array initializer.");
    const auto trim = [](const Text& value)
    {
        size_t a = 0, b = value.Length();
        while (a < b && (unsigned char)value[a] <= 32)
            ++a;
        while (b > a && (unsigned char)value[b - 1] <= 32)
            --b;
        return value.Substring(a, b - a);
    };
    Array<Text> elements;
    Text part;
    int depth = 0;
    bool comments = false, significant = false;
    for (size_t n = first + 1; n + 1 < last; ++n)
    {
        const auto& token = tokens[n];
        if (token.kind == Token::ControlChar)
        {
            if (token.text.Equals(Text("[")) || token.text.Equals(Text("{")) || token.text.Equals(Text("(")))
                ++depth;
            else if (token.text.Equals(Text("]")) || token.text.Equals(Text("}")) || token.text.Equals(Text(")")))
                --depth;
            if (depth < 0)
                return Fail(error, "Unbalanced array initializer.");
            if (!depth && token.text.Equals(Text(",")))
            {
                elements.Add(trim(part));
                part.Clear();
                significant = false;
                continue;
            }
        }
        if (token.kind == Token::Comment)
            comments = true;
        if (!token.IsTrivia())
            significant = true;
        part.Append(token.text);
    }
    if (depth)
        return Fail(error, "Unbalanced array initializer.");
    Text tail;
    if (significant)
        elements.Add(trim(part));
    else
        tail = trim(part);
    bool multiline =
        format.Mode == ArrayLayout::Force1ElementLayout || elements.Count() > format.ElementsPerLine || comments;
    for (const auto& element : elements)
        if (strchr(element.CStr(), '\n') || strchr(element.CStr(), '\r'))
            multiline = true;
    if (!elements.Count() && tail.IsEmpty())
        multiline = false;
    output.Clear();
    Text before, after;
    bool beforeComment = false, afterComment = false;
    for (size_t n = 0; n < first; ++n)
    {
        before.Append(tokens[n].text);
        beforeComment = beforeComment || tokens[n].kind == Token::Comment;
    }
    for (size_t n = last; n < tokens.Count(); ++n)
        if (tokens[n].kind != Token::EndOfFile)
        {
            after.Append(tokens[n].text);
            afterComment = afterComment || tokens[n].kind == Token::Comment;
        }
    if (beforeComment)
        output.Append(before);
    if (multiline)
    {
        output.Append(newline);
        output.Append(indent);
    }
    output.Append("[");
    for (size_t n = 0; n < elements.Count(); ++n)
    {
        if (multiline)
        {
            output.Append(newline);
            output.Append(indent);
            output.Append(format.Indent);
        }
        else if (n)
            output.Append(" ");
        const auto& element = elements[n];
        size_t commentOffset = element.Length(), at = 0;
        bool trailingLineComment = false;
        for (const auto& token : Tokenizer::Tokenize(element))
        {
            if (token.kind != Token::EndOfFile && token.kind != Token::Whitespace && token.kind != Token::NewLine)
            {
                trailingLineComment = token.kind == Token::Comment && token.text.Length() >= 2 &&
                                      token.text[0] == '/' && token.text[1] == '/';
                commentOffset = at;
            }
            at += token.text.Length();
        }
        if (n + 1 < elements.Count() && trailingLineComment)
        {
            output.Append(element.Substring(0, commentOffset));
            output.Append(", ");
            output.Append(element.Substring(commentOffset));
        }
        else
        {
            output.Append(element);
            if (n + 1 < elements.Count())
                output.Append(",");
        }
    }
    if (multiline)
    {
        if (!tail.IsEmpty())
        {
            output.Append(newline);
            output.Append(indent);
            output.Append(format.Indent);
            output.Append(tail);
        }
        output.Append(newline);
        output.Append(indent);
    }
    output.Append("]");
    if (afterComment)
        output.Append(after);
    return true;
}
bool SourceModel::FormatFieldArray(VariableDeclaration& field, const ArrayFormat& format, Text& error)
{
    if (!field.HasDefault || !field.Default || !field.Default->IsArray)
        return Fail(error, "Field has no array initializer.");
    if (format.Mode == ArrayLayout::Preserve)
        return true;
    Text input;
    for (const auto& token : field.Default->Tokens)
        input.Append(token.text);
    Text raw = field.Generate(), indent, newline(strstr(raw.CStr(), "\r\n") ? "\r\n" : "\n");
    auto tokens = Tokenizer::Tokenize(raw);
    size_t offset = 0, line = 0;
    for (const auto& token : tokens)
    {
        if (token.text.Equals(field.Name) && token.kind == Token::Identifier)
        {
            size_t at = line;
            while (at < raw.Length() && (raw[at] == ' ' || raw[at] == '\t'))
                ++at;
            indent = raw.Substring(line, at - line);
            break;
        }
        offset += token.text.Length();
        if (token.kind == Token::NewLine)
            line = offset;
    }
    Text output;
    if (!FormatArrayInitializer(input, output, error, format, indent, newline))
        return false;
    return SetInitializer(field, output, error);
}
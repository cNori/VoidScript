#include "Internal/SourceParser.h"
#include "../../Diagnostic.h"

auto Source::Parser::Report(const char* message, size_t token, bool warning) -> void
{
    if (!warning)
        _errors = true;
    size_t line = 1, column = 1;
    if (token < _tokens.Count())
    {
        const auto& item = _tokens[token];
        line = _lines[static_cast<size_t>(item.line)].SourceLine + 1;
        column = _lines[static_cast<size_t>(item.line)].SourceColumn + static_cast<size_t>(item.col) + 1;
    }
    char position[96];
    snprintf(position,
             sizeof(position),
             "line %llu, column %llu: ",
             static_cast<unsigned long long>(line),
             static_cast<unsigned long long>(column));
    VEUtils::String text(warning ? "warning VS0302: " : "error VS0301: ");
    text.Append(position);
    text.Append(message);
    Diagnostic::Write(text);
}

auto Source::Parser::Is(size_t index, const char* text) const -> bool
{
    return index < _tokens.Count() && strcmp(_tokens[index].text.CStr(), text) == 0;
}

auto Source::Parser::Symbol(size_t index, char value) const -> bool
{
    return index < _tokens.Count() && _tokens[index].kind == Token::ControlChar && _tokens[index].text.Length() == 1 &&
           _tokens[index].text[0] == value;
}

auto Source::Parser::Skip(size_t index) const -> size_t
{
    while (index < _tokens.Count() && _tokens[index].IsTrivia())
        ++index;
    return index;
}

auto Source::Parser::EndOffset(size_t next) const -> size_t
{
    return next == 0 ? 0 : _offsets[next - 1] + _tokens[next - 1].text.Length();
}

auto Source::Parser::EndingLength(Line::EndingKind ending) -> size_t
{
    return ending == Line::EndingKind::None ? 0 : ending == Line::EndingKind::CRLF ? 2 : 1;
}

auto Source::Parser::EndingText(Line::EndingKind ending) -> const char*
{
    return ending == Line::EndingKind::CRLF ? "\r\n"
           : ending == Line::EndingKind::LF ? "\n"
           : ending == Line::EndingKind::CR ? "\r"
                                            : "";
}

auto Source::Parser::IncludeTrailing(size_t next) const -> size_t
{
    while (next < _tokens.Count())
    {
        if (_tokens[next].kind == Token::NewLine)
            return next + 1;
        if (!_tokens[next].IsTrivia())
            break;
        ++next;
    }
    return next;
}

auto Source::Parser::Slice(size_t first, size_t last) const -> LineArray
{
    LineArray output;
    if (first >= last)
        return output;
    size_t low = 0, high = _lines.Count();
    while (low < high)
    {
        const size_t middle = low + (high - low) / 2;
        if (_lineOffsets[middle] <= first)
            low = middle + 1;
        else
            high = middle;
    }
    for (size_t i = low ? low - 1 : 0; i < _lines.Count() && _lineOffsets[i] < last; ++i)
    {
        const auto& original = _lines[i];
        const size_t length = original.Raw.Length() + EndingLength(original.Ending);
        const size_t from = first > _lineOffsets[i] ? first - _lineOffsets[i] : 0;
        const size_t to = last - _lineOffsets[i] < length ? last - _lineOffsets[i] : length;
        if (from >= to)
            continue;
        Line line;
        line.SourceLine = original.SourceLine;
        line.SourceColumn = original.SourceColumn + from;
        const size_t rawFrom = from < original.Raw.Length() ? from : original.Raw.Length();
        const size_t rawTo = to < original.Raw.Length() ? to : original.Raw.Length();
        line.Raw = original.Raw.Substring(rawFrom, rawTo - rawFrom);
        if (to > original.Raw.Length())
        {
            const size_t begin = from > original.Raw.Length() ? from - original.Raw.Length() : 0;
            const size_t count = to - original.Raw.Length() - begin;
            line.Ending = count == 2                                   ? Line::EndingKind::CRLF
                          : EndingText(original.Ending)[begin] == '\r' ? Line::EndingKind::CR
                                                                       : Line::EndingKind::LF;
        }
        for (const auto& token : original.Tokens)
        {
            const size_t tokenStart = static_cast<size_t>(token.col), tokenEnd = tokenStart + token.text.Length();
            const size_t begin = tokenStart > from ? tokenStart : from;
            const size_t finish = tokenEnd < to ? tokenEnd : to;
            if (begin >= finish)
                continue;
            Token fragment = token;
            fragment.text = token.text.Substring(begin - tokenStart, finish - begin);
            fragment.line = static_cast<int>(output.Count());
            fragment.col = static_cast<int>(begin - from);
            line.Tokens.Add(static_cast<Token&&>(fragment));
        }
        output.Add(static_cast<Line&&>(line));
    }
    return output;
}

auto Source::Parser::AddText(VEUtils::Array<Anchor>& anchors, size_t first, size_t last) -> void
{
    if (first == last)
        return;
    auto segment = MakeAnchor<FileSegment>();
    segment->SetLines(Slice(first, last));
    anchors.Add(static_cast<Anchor&&>(segment));
}

auto Source::Parser::ByteAt(size_t token) const -> size_t
{
    return token < _offsets.Count() ? _offsets[token] : _length;
}

auto Source::Parser::TrimEnd(size_t first, size_t end) const -> size_t
{
    while (end > first && _tokens[end - 1].IsTrivia())
        --end;
    return end;
}

auto Source::Parser::CopyTokens(size_t first, size_t end, VEUtils::Array<Token>& output) const -> void
{
    for (size_t i = first; i < end; ++i)
        output.Add(_tokens[i]);
}

auto Source::Parser::AngleEnd(size_t first) const -> size_t
{
    size_t depth = 0;
    for (size_t n = first; n < _tokens.Count(); ++n)
    {
        if (Symbol(n, '<'))
            ++depth;
        else if (Symbol(n, '>') && depth && !--depth)
            return n + 1;
        else if (Symbol(n, ';') && depth)
            return None;
    }
    return None;
}

auto Source::Parser::ExpandLines(const LineArray& input) -> LineArray
{
    LineArray output;
    for (const auto& line : input)
    {
        if (line.Type == Line::TypeKind::AnchorReference)
        {
            if (!line.Reference)
                continue;
            auto child = ExpandLines(line.Reference->GetLines());
            for (auto& item : child)
                output.Add(static_cast<Line&&>(item));
        }
        else
            output.Add(line);
    }
    return output;
}

auto Source::Parser::TokenizeLines(const VEUtils::String& source) -> LineArray
{
    LineArray lines;
    VEUtils::Array<size_t> starts;
    size_t first = 0;
    for (size_t i = 0; i < source.Length(); ++i)
    {
        if (source[i] != '\r' && source[i] != '\n')
            continue;
        Line line;
        line.Raw = source.Substring(first, i - first);
        line.SourceLine = lines.Count();
        line.Ending = source[i] == '\n' ? Line::EndingKind::LF : Line::EndingKind::CR;
        if (source[i] == '\r' && i + 1 < source.Length() && source[i + 1] == '\n')
        {
            line.Ending = Line::EndingKind::CRLF;
            ++i;
        }
        starts.Add(first);
        lines.Add(static_cast<Line&&>(line));
        first = i + 1;
    }
    Line tail;
    tail.Raw = source.Substring(first);
    tail.SourceLine = lines.Count();
    starts.Add(first);
    lines.Add(static_cast<Line&&>(tail));

    // Tokenize once across the document so block comments keep their lexical context.
    const auto tokens = Tokenizer::Tokenize(source);
    size_t offset = 0, lineIndex = 0;
    for (const auto& token : tokens)
    {
        const size_t end = offset + token.text.Length();
        while (offset < end)
        {
            while (lineIndex + 1 < lines.Count() && offset >= starts[lineIndex + 1])
                ++lineIndex;
            const size_t lineEnd =
                starts[lineIndex] + lines[lineIndex].Raw.Length() + EndingLength(lines[lineIndex].Ending);
            const size_t finish = end < lineEnd ? end : lineEnd;
            Token fragment = token;
            fragment.text = token.text.Substring(offset - (end - token.text.Length()), finish - offset);
            fragment.line = static_cast<int>(lineIndex);
            fragment.col = static_cast<int>(offset - starts[lineIndex]);
            lines[lineIndex].Tokens.Add(static_cast<Token&&>(fragment));
            offset = finish;
        }
    }
    return lines;
}

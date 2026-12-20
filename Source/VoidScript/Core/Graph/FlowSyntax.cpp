#include "Internal/LoweringBuilder.h"

auto NodeLowerer::Builder::FlowParseScope(const decltype(Tokenizer::Tokenize(Text()))& tokens, size_t& cursor) -> size_t
{
    const size_t root = _flowSyntax.Count();
    _flowSyntax.Add(FlowSyntax{});
    while (cursor < tokens.Count() && !tokens[cursor].text.Equals(Text("}")))
    {
        if (tokens[cursor].text.Equals(Text(";")))
        {
            ++cursor;
            continue;
        }
        if (tokens[cursor].text.Equals(Text("[")))
        {
            int depth = 1;
            ++cursor;
            while (cursor < tokens.Count() && depth)
            {
                if (tokens[cursor].text.Equals(Text("[")))
                    ++depth;
                else if (tokens[cursor].text.Equals(Text("]")))
                    --depth;
                ++cursor;
            }
            continue;
        }
        FlowSyntax item;
        item.Line = size_t(tokens[cursor].line) + 1;
        item.Column = size_t(tokens[cursor].col) + 1;
        item.SourceNode = _flowParseNode;
        _cursorPosition = {item.SourceNode, item.Line, item.Column};
        if (tokens[cursor].text.Equals(Text("local")))
        {
            item.Type = FlowSyntax::Local;
            int depth = 0;
            do
            {
                const auto& t = tokens[cursor++].text;
                item.Expression.Append(t.CStr());
                item.Expression.Append(" ");
                if (t.Equals(Text("{")))
                    ++depth;
                else if (t.Equals(Text("}")))
                    --depth;
            } while (cursor < tokens.Count() &&
                     (depth || !item.Expression.Length() || !tokens[cursor - 1].text.Equals(Text("}"))));
        }
        else if (tokens[cursor].text.Equals(Text("return")) || tokens[cursor].text.Equals(Text("goto")))
        {
            item.Type = tokens[cursor++].text.Equals(Text("return")) ? FlowSyntax::Return : FlowSyntax::Goto;
            while (cursor < tokens.Count() && !tokens[cursor].text.Equals(Text(";")))
                item.Expression.Append(tokens[cursor++].text.CStr());
            if (cursor == tokens.Count())
            {
                Fail("Expected ';' after flow transfer.");
                return SIZE_MAX;
            }
            ++cursor;
            if (item.Type == FlowSyntax::Return && item.Expression.Length())
            {
                Fail("Return values must be wired to output pins.");
                return SIZE_MAX;
            }
        }
        else
        {
            size_t colon = cursor;
            while (colon < tokens.Count() && !tokens[colon].text.Equals(Text(":")) &&
                   !tokens[colon].text.Equals(Text("(")) && !tokens[colon].text.Equals(Text("=")) &&
                   !tokens[colon].text.Equals(Text(";")))
                ++colon;
            if (colon < tokens.Count() && tokens[colon].text.Equals(Text(":")))
            {
                item.Type = FlowSyntax::Entry;
                while (cursor < colon)
                {
                    if (tokens[cursor].kind == Tokenizer::Token::Number && cursor > 0 &&
                        !tokens[cursor - 1].text.Equals(Text("[")))
                    {
                        item.Name.Append("[");
                        item.Name.Append(tokens[cursor++].text.CStr());
                        item.Name.Append("]");
                    }
                    else
                        item.Name.Append(tokens[cursor++].text.CStr());
                }
                ++cursor;
                if (cursor >= tokens.Count() || !tokens[cursor++].text.Equals(Text("{")))
                {
                    Fail("Flow entry needs its source scope: ", item.Name);
                    return SIZE_MAX;
                }
                const auto nested = FlowParseScope(tokens, cursor);
                if (nested == SIZE_MAX)
                    return SIZE_MAX;
                item.Children.Add(nested);
            }
            else
            {
                item.Type = FlowSyntax::Call;
                if (tokens[cursor].text.Equals(Text("node")))
                {
                    if (cursor + 2 >= tokens.Count() || !tokens[cursor + 2].text.Equals(Text("=")))
                    {
                        Fail("Expected node name = call(...).");
                        return SIZE_MAX;
                    }
                    item.Name = tokens[cursor + 1].text;
                    cursor += 3;
                }
                if (cursor < tokens.Count())
                {
                    item.Line = size_t(tokens[cursor].line) + 1;
                    item.Column = size_t(tokens[cursor].col) + 1;
                    _cursorPosition = {item.SourceNode, item.Line, item.Column};
                }
                int round = 0, square = 0;
                while (cursor < tokens.Count())
                {
                    const auto& t = tokens[cursor].text;
                    if (!round && !square && (t.Equals(Text("{")) || t.Equals(Text(";")) || t.Equals(Text("}"))))
                        break;
                    if (t.Equals(Text("(")))
                        ++round;
                    else if (t.Equals(Text(")")))
                        --round;
                    if (t.Equals(Text("[")))
                        ++square;
                    else if (t.Equals(Text("]")))
                        --square;
                    item.Expression.Append(t.CStr());
                    ++cursor;
                }
                if (cursor < tokens.Count() && tokens[cursor].text.Equals(Text("{")))
                {
                    ++cursor;
                    const auto callbacks = FlowParseScope(tokens, cursor);
                    if (callbacks == SIZE_MAX)
                        return SIZE_MAX;
                    item.Children.Add(callbacks);
                }
                else if (cursor < tokens.Count() && tokens[cursor].text.Equals(Text(";")))
                    ++cursor;
                else
                {
                    Fail("Expected ';' or callback scope after call: ", item.Expression);
                    return SIZE_MAX;
                }
            }
        }
        const auto index = _flowSyntax.Count();
        _flowSyntax.Add(item);
        _flowSyntax[root].Children.Add(index);
    }
    if (cursor < tokens.Count())
        ++cursor;
    return root;
}

auto NodeLowerer::Builder::FlowParse(const NodeDeclaration& declaration) -> size_t
{
    decltype(Tokenizer::Tokenize(Text())) tokens;
    const auto* previousParse = _flowParseNode;
    _flowParseNode = &declaration;
    struct RestoreParse
    {
        const NodeDeclaration*& Value;
        const NodeDeclaration* Previous;
        ~RestoreParse()
        {
            Value = Previous;
        }
    } restoreParse{_flowParseNode, previousParse};
    for (const auto& token : Tokenizer::Tokenize(declaration.Generate()))
        if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
            tokens.Add(token);
    size_t cursor = 0;
    int round = 0, square = 0;
    while (cursor < tokens.Count())
    {
        const auto& t = tokens[cursor++].text;
        if (t.Equals(Text("[")))
            ++square;
        else if (t.Equals(Text("]")))
            --square;
        else if (!square && t.Equals(Text("(")))
            ++round;
        else if (!square && t.Equals(Text(")")))
            --round;
        else if (!round && !square && t.Equals(Text("{")))
        {
            const auto body = FlowParseScope(tokens, cursor);
            if (body == SIZE_MAX || !FlowValidateEntries(body, declaration) || !FlowValidateAccess(body, declaration))
                return SIZE_MAX;
            return body;
        }
    }
    Fail("Source declaration has no body: ", declaration.Name);
    return SIZE_MAX;
}

#pragma once
#include "Program.h"
#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <errno.h>

// Compile-time token generator. It never mutates editable source or emits
// runtime loops. Expanded tokens retain their template's original locations.
class AssemblyPreprocessor
{
public:
    using Text = AssemblyProgram::Text;
    using Tokens = decltype(Tokenizer::Tokenize(Text()));
    struct Constant
    {
        Text Name;
        size_t Value = 0;
    };
    using Constants = VEUtils::Array<Constant>;
    struct Result
    {
        bool Success = false;
        Tokens Expanded;
        Text Error;
    };

private:
    struct Expression
    {
        const char* Text;
        const Constants& Scope;
        size_t At = 0;
        bool Valid = true;
        void Space()
        {
            while (Text[At] == ' ' || Text[At] == '\t' || Text[At] == '\r' || Text[At] == '\n')
                ++At;
        }
        size_t Atom()
        {
            Space();
            if (Text[At] == '(')
            {
                ++At;
                const size_t value = Sum();
                Space();
                if (Text[At] != ')')
                    Valid = false;
                else
                    ++At;
                return value;
            }
            if (Text[At] == '+')
            {
                ++At;
                return Atom();
            }
            if (VEUtils::IsDigit(Text[At]))
            {
                char* end = nullptr;
                errno = 0;
                const auto value = strtoull(Text + At, &end, 0);
                if (errno == ERANGE || value > SIZE_MAX || end == Text + At)
                    Valid = false;
                At = static_cast<size_t>(end - Text);
                return static_cast<size_t>(value);
            }
            const size_t start = At;
            while (VEUtils::IsLetterOrDigit(Text[At]) || Text[At] == '_' || Text[At] == '.')
                ++At;
            if (At == start)
            {
                Valid = false;
                return 0;
            }
            for (size_t i = Scope.Count(); i > 0; --i)
                if (Scope[i - 1].Name.Length() == At - start &&
                    !memcmp(Scope[i - 1].Name.CStr(), Text + start, At - start))
                    return Scope[i - 1].Value;
            Valid = false;
            return 0;
        }
        size_t Product()
        {
            size_t value = Atom();
            Space();
            while (Valid && (Text[At] == '*' || Text[At] == '/' || Text[At] == '%'))
            {
                const char op = Text[At++];
                const size_t rhs = Atom();
                if (op == '*')
                {
                    if (rhs && value > SIZE_MAX / rhs)
                        Valid = false;
                    else
                        value *= rhs;
                }
                else if (!rhs)
                    Valid = false;
                else
                    value = op == '/' ? value / rhs : value % rhs;
                Space();
            }
            return value;
        }
        size_t Sum()
        {
            size_t value = Product();
            Space();
            while (Valid && (Text[At] == '+' || Text[At] == '-'))
            {
                const char op = Text[At++];
                const size_t rhs = Product();
                if (op == '+')
                {
                    if (value > SIZE_MAX - rhs)
                        Valid = false;
                    else
                        value += rhs;
                }
                else if (value < rhs)
                    Valid = false;
                else
                    value -= rhs;
                Space();
            }
            return value;
        }
    };
    static Text Number(size_t value)
    {
        char buffer[32];
        snprintf(buffer, sizeof(buffer), "%llu", static_cast<unsigned long long>(value));
        return Text(buffer);
    }
    class Generator
    {
        const Tokens& _tokens;
        Result& _result;
        size_t _limit, _work = 0;
        bool Fail(const char* message, size_t at)
        {
            _result.Error.Assign(message);
            if (at < _tokens.Count())
            {
                _result.Error.Append(" at source line ");
                _result.Error.Append(Number(static_cast<size_t>(_tokens[at].line) + 1).CStr());
            }
            return false;
        }
        size_t Meaningful(size_t at, size_t end) const
        {
            while (at < end && _tokens[at].IsTrivia())
                ++at;
            return at;
        }
        size_t LineEnd(size_t at, size_t end) const
        {
            while (at < end && _tokens[at].kind != Tokenizer::Token::NewLine)
                ++at;
            return at;
        }
        bool Emit(size_t begin, size_t end, const Constants& scope)
        {
            for (size_t at = begin; at < end; ++at)
            {
                auto token = _tokens[at];
                if (token.kind == Tokenizer::Token::EndOfFile)
                    continue;
                if (token.kind == Tokenizer::Token::Identifier)
                {
                    Text key = token.text;
                    size_t last = at;
                    const size_t dot = Meaningful(at + 1, end), member = dot < end ? Meaningful(dot + 1, end) : end;
                    if (dot < end && _tokens[dot].text.Equals(Text(".")) && member < end &&
                        _tokens[member].kind == Tokenizer::Token::Identifier)
                    {
                        key.Append(".");
                        key.Append(_tokens[member].text.CStr());
                        last = member;
                    }
                    for (size_t c = scope.Count(); c > 0; --c)
                        if (scope[c - 1].Name.Equals(key))
                        {
                            token.text = Number(scope[c - 1].Value);
                            token.kind = Tokenizer::Token::Number;
                            at = last;
                            break;
                        }
                }
                if (_result.Expanded.Count() >= _limit)
                    return Fail("Preprocessor expansion limit exceeded", at);
                if (!_result.Expanded.Add(token))
                    return Fail("Preprocessor token allocation overflow", at);
            }
            return true;
        }

    public:
        Generator(const Tokens& tokens, Result& result, size_t limit) : _tokens(tokens), _result(result), _limit(limit)
        {
        }
        bool Run(size_t begin, size_t end, const Constants& scope, size_t depth = 0)
        {
            if (depth > 128)
                return Fail("Preprocessor nesting is too deep", begin);
            for (size_t at = begin; at < end;)
            {
                if (!_tokens[at].text.Equals(Text("#")))
                {
                    size_t next = at + 1;
                    while (next < end && !_tokens[next].text.Equals(Text("#")))
                        ++next;
                    if (!Emit(at, next, scope))
                        return false;
                    at = next;
                    continue;
                }
                const size_t directive = Meaningful(at + 1, end), lineEnd = LineEnd(at, end);
                if (directive >= lineEnd)
                    return Fail("Expected preprocessor directive", at);
                const auto& name = _tokens[directive].text;
                if (name.Equals(Text("coppy")) || name.Equals(Text("copy")))
                {
                    if (!Emit(directive + 1, lineEnd, scope))
                        return false;
                    at = lineEnd;
                    continue;
                }
                if (!name.Equals(Text("for")))
                    return Fail("Unknown or unmatched preprocessor directive", directive);
                size_t comma = directive + 1;
                while (comma < lineEnd && !_tokens[comma].text.Equals(Text(",")))
                    ++comma;
                const size_t variable = Meaningful(comma + 1, lineEnd),
                             trailing = variable < lineEnd ? Meaningful(variable + 1, lineEnd) : lineEnd;
                if (comma == lineEnd || variable == lineEnd || trailing != lineEnd ||
                    _tokens[variable].kind != Tokenizer::Token::Identifier)
                    return Fail("Expected #for count,index", at);
                Text expression;
                for (size_t i = directive + 1; i < comma; ++i)
                    if (_tokens[i].kind != Tokenizer::Token::Comment)
                        expression.Append(_tokens[i].text.CStr());
                Expression evaluation{expression.CStr(), scope};
                const size_t count = evaluation.Sum();
                evaluation.Space();
                if (!evaluation.Valid || evaluation.Text[evaluation.At])
                    return Fail("Unresolved, invalid or overflowing #for count", at);
                size_t close = lineEnd, nesting = 1, after = end;
                while (close < end)
                {
                    if (_tokens[close].text.Equals(Text("#")))
                    {
                        const size_t command = Meaningful(close + 1, end);
                        if (command < end && _tokens[command].text.Equals(Text("for")))
                            ++nesting;
                        if (command < end && _tokens[command].text.Equals(Text("end")) && --nesting == 0)
                        {
                            after = LineEnd(command, end);
                            if (Meaningful(command + 1, after) != after)
                                return Fail("Unexpected tokens after #end", command);
                            break;
                        }
                    }
                    ++close;
                }
                if (close == end)
                    return Fail("Missing #end for #for", at);
                Constants loop = scope;
                Constant index;
                index.Name = _tokens[variable].text;
                if (!loop.Add(index))
                    return Fail("Preprocessor scope allocation overflow", at);
                for (size_t value = 0; value < count; ++value)
                {
                    if (++_work > _limit)
                        return Fail("Preprocessor expansion limit exceeded", at);
                    loop[loop.Count() - 1].Value = value;
                    if (!Run(lineEnd, close, loop, depth + 1))
                        return false;
                }
                at = after;
            }
            return true;
        }
    };

public:
    static Result Expand(const Tokens& source, const Constants& constants, size_t tokenLimit = 1024 * 1024)
    {
        Result result;
        Generator generator(source, result, tokenLimit);
        result.Success = generator.Run(0, source.Count(), constants);
        if (!result.Success)
            result.Expanded.Clear();
        return result;
    }
};

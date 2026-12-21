#pragma once
#include "../VEUtils.h"
#include "../../Diagnostic.h"

class Tokenizer
{
public:
    struct Token
    {
        enum Kind
        {
            Invalid,
            Whitespace,
            NewLine,
            Comment,

            Identifier,
            Number,
            String,

            ControlChar,
            EndOfFile,
            Character,
        };
        Tokenizer::Token::Kind kind;
        VEUtils::String text;
        int line;
        int col;
        bool IsTrivia() const
        {
            return kind == Tokenizer::Token::Kind::Whitespace || kind == Tokenizer::Token::Kind::NewLine ||
                   kind == Tokenizer::Token::Kind::Comment;
        }
    };

    class Stream
    {
        VEUtils::Array<Tokenizer::Token> Tokens;
        size_t Index = 0;

        Stream(const VEUtils::Array<Tokenizer::Token>& tokens)
        {
            Tokens = tokens;
        }

        Tokenizer::Token Peek(int offset = 0)
        {
            if (!Tokens.Count())
                return Token{Token::EndOfFile, {}, 0, 0};
            size_t i = Index;
            const size_t distance = offset < 0 ? size_t(-static_cast<long long>(offset)) : size_t(offset);
            if (offset < 0)
                i = distance > i ? 0 : i - distance;
            else
                i = distance > Tokens.Count() - 1 - i ? Tokens.Count() - 1 : i + distance;
            return Tokens[i];
        }

        Tokenizer::Token Next()
        {
            auto t = Peek(0);
            Advance();
            return t;
        }

        void Advance(int count = 1)
        {
            if (!Tokens.Count())
            {
                Index = 0;
                return;
            }
            const size_t distance = count < 0 ? size_t(-static_cast<long long>(count)) : size_t(count);
            if (count < 0)
                Index = distance > Index ? 0 : Index - distance;
            else
                Index = distance > Tokens.Count() - 1 - Index ? Tokens.Count() - 1 : Index + distance;
        }

        bool IsEOF()
        {
            return Index + 1 < Tokens.Count();
        }

        // Collect trivia without losing it
        VEUtils::Array<Tokenizer::Token> ReadTrivia()
        {
            auto trivia = VEUtils::Array<Tokenizer::Token>();
            while (true)
            {
                auto t = Peek();
                if (t.IsTrivia())
                {
                    trivia.Add(t);
                    Advance();
                    continue;
                }
                break;
            }

            return trivia;
        }

        void SkipNoise()
        {
            while (true)
            {
                auto t = Peek();
                if (t.IsTrivia())
                {
                    Advance();
                    continue;
                }
                break;
            }
        }

        bool TryExpect(Tokenizer::Token::Kind kind, Tokenizer::Token& outToken)
        {
            outToken = Peek();

            if (outToken.kind != kind)
            {
                return false;
            }

            Advance();
            return true;
        }
    };

    static VEUtils::Array<Tokenizer::Token> Tokenize(const VEUtils::String& InStringRaw)
    {
        VEUtils::Array<Tokenizer::Token> tokens{};
        if (InStringRaw.IsEmpty())
        {
            return tokens;
        };

        int line = 0;
        int col = 0;
        int i = 0;

        auto Peek = [&](int off = 0) -> char { return (i + off < InStringRaw.Length()) ? InStringRaw[i + off] : '\0'; };
        auto Advance = [&]() -> void
        {
            if (i >= InStringRaw.Length())
                return;

            if (InStringRaw[i] == '\r' || InStringRaw[i] == '\n')
            {
                if (InStringRaw[i] == '\r' && static_cast<size_t>(i + 1) < InStringRaw.Length() &&
                    InStringRaw[i + 1] == '\n')
                    i++;
                i++;
                line++;
                col = 0;
            }
            else
            {
                i++;
                col++;
            }
        };

        auto Add = [&](Token::Kind kind, VEUtils::String text, int l, int c) -> void
        { tokens.Add(Tokenizer::Token{kind, text, l, c}); };

        auto IsNewLine = [&](char c) -> bool { return c == '\r' || c == '\n'; };

        while (i < InStringRaw.Length())
        {
            char ch = Peek();

            if (i == 0 && InStringRaw.Length() >= 3 && static_cast<unsigned char>(ch) == 0xEF &&
                static_cast<unsigned char>(Peek(1)) == 0xBB && static_cast<unsigned char>(Peek(2)) == 0xBF)
            {
                Add(Token::Kind::Whitespace, InStringRaw.Substring(0, 3), line, col);
                i += 3;
                continue;
            }

            // whitespace: group spaces/tabs
            if (ch == ' ' || ch == '\t')
            {
                int l = line;
                int c = col;

                int start = i;
                while (Peek() == ' ' || Peek() == '\t')
                    Advance();

                auto ws = InStringRaw.Substring(start, i - start);
                Add(Token::Kind::Whitespace, ws, l, c);
                continue;
            }

            // Preserve both Windows and Unix line endings as one logical newline.
            if (IsNewLine(ch))
            {
                int start = i;
                int l = line;
                int c = col;
                if (ch == '\r')
                {
                    i++;
                    if (Peek() == '\n')
                        i++;
                    line++;
                    col = 0;
                }
                else
                    Advance();
                Add(Token::Kind::NewLine, InStringRaw.Substring(start, i - start), l, c);
                continue;
            }

            // single char symbols
            {
                int l = line;
                int c = col;

                switch (ch)
                {
                case '(':
                case ')':
                case '{':
                case '}':
                case '[':
                case ']':
                case ',':
                case ':':
                case ';':
                case '.':
                case '=':
                case '&': // Reference parameters and fields.
                case '#':
                case '<':
                case '>':
                    Add(Token::Kind::ControlChar, VEUtils::String(ch), l, c);
                    Advance();
                    continue;
                case '\n':
                    Add(Token::Kind::NewLine, VEUtils::String(ch), l, c);
                    Advance();
                    continue;
                }
            }

            // ignore \r completely
            if (ch == '\r')
            {
                Advance();
                continue;
            }

            // comment //
            if (ch == '/' && Peek(1) == '/')
            {
                int l = line;
                int c = col;

                //Advance(); // '/'
                //Advance(); // '/'

                int start = i;
                while (i < InStringRaw.Length() && !IsNewLine(Peek()))
                    Advance();

                auto txt = InStringRaw.Substring(start, i - start);
                Add(Token::Kind::Comment, txt, l, c);
                continue;
            }

            // Delimited comments stay opaque, including any brackets or quotes inside them.
            if (ch == '/' && Peek(1) == '*')
            {
                int l = line, c = col, start = i;
                Advance();
                Advance();
                bool terminated = false;
                while (static_cast<size_t>(i) < InStringRaw.Length())
                {
                    if (Peek() == '*' && Peek(1) == '/')
                    {
                        Advance();
                        Advance();
                        terminated = true;
                        break;
                    }
                    Advance();
                }
                Add(terminated ? Token::Kind::Comment : Token::Kind::Invalid,
                    InStringRaw.Substring(start, i - start),
                    l,
                    c);
                continue;
            }

            // identifier
            if (VEUtils::IsLetter(ch) || ch == '_')
            {
                int l = line;
                int c = col;

                int start = i;
                while (VEUtils::IsLetterOrDigit(Peek()) || Peek() == '_')
                    Advance();

                auto id = InStringRaw.Substring(start, i - start);
                Add(Token::Kind::Identifier, id, l, c);
                continue;
            }

            // number (int/float, supports leading '-')
            if (VEUtils::IsDigit(ch) || (ch == '-' && VEUtils::IsDigit(Peek(1))))
            {
                int l = line;
                int c = col;

                int start = i;
                if (ch == '-')
                    Advance();

                bool dot = false;
                while (true)
                {
                    char p = Peek();
                    if (VEUtils::IsDigit(p))
                    {
                        Advance();
                    }
                    else if (p == '.' && !dot && VEUtils::IsDigit(Peek(1)))
                    {
                        dot = true;
                        Advance();
                    }
                    else
                        break;
                }

                auto num = InStringRaw.Substring(start, i - start);
                Add(Token::Kind::Number, num, l, c);
                continue;
            }

            // string
            if (ch == '"' || ch == '\'')
            {
                int l = line;
                int c = col;

                int start = i;
                Advance(); // opening "

                bool terminated = false;
                while (i < InStringRaw.Length() && !IsNewLine(Peek()))
                {
                    if (Peek() == ch)
                    {
                        Advance();
                        terminated = true;
                        break;
                    }
                    if (Peek() == '\\')
                    {
                        Advance();
                        if (i < InStringRaw.Length() && !IsNewLine(Peek()))
                            Advance();
                    }
                    else
                        Advance();
                }
                Add(terminated ? (ch == '"' ? Token::Kind::String : Token::Kind::Character) : Token::Kind::Invalid,
                    InStringRaw.Substring(start, i - start),
                    l,
                    c);
                continue;
            }
            // invalid char fallback
            Add(Token::Kind::Invalid, VEUtils::String(ch), line, col);
            Advance();
        }
        return tokens;
    }
};

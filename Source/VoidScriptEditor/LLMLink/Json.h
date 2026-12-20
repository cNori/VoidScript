#pragma once
#include "../../VoidScript/Core/Text/Source.h"
#include <stdio.h>

namespace LLMLink
{
    using Text = decltype(Source::Line().Raw);

    inline void Number(Text& output, unsigned long long value)
    {
        char buffer[32];
        snprintf(buffer, sizeof(buffer), "%llu", value);
        output.Append(buffer);
    }

    // UTF-8 output. Invalid byte fragments (for example unsupported identifier bytes)
    // remain representable as byte escapes.
    inline void String(Text& output, const Text& value)
    {
        static const char hex[] = "0123456789abcdef";
        output.Append("\"");
        for (size_t i = 0; i < value.Length(); ++i)
        {
            const unsigned char ch = static_cast<unsigned char>(value[i]);
            if (ch == '"')
                output.Append("\\\"");
            else if (ch == '\\')
                output.Append("\\\\");
            else if (ch < 32)
            {
                char escaped[] = {'\\', 'u', '0', '0', hex[ch >> 4], hex[ch & 15]};
                output.Append(escaped, sizeof(escaped));
            }
            else if (ch < 128)
                output.Append(value.CStr() + i, 1);
            else
            {
                size_t length = ch >= 0xC2 && ch <= 0xDF   ? 2
                                : ch >= 0xE0 && ch <= 0xEF ? 3
                                : ch >= 0xF0 && ch <= 0xF4 ? 4
                                                           : 0;
                bool valid = length != 0 && length <= value.Length() - i;
                for (size_t j = 1; valid && j < length; ++j)
                    valid = (static_cast<unsigned char>(value[i + j]) & 0xC0) == 0x80;
                if (valid && length >= 3)
                {
                    const unsigned char second = static_cast<unsigned char>(value[i + 1]);
                    valid = !(ch == 0xE0 && second < 0xA0) && !(ch == 0xED && second >= 0xA0) &&
                            !(ch == 0xF0 && second < 0x90) && !(ch == 0xF4 && second >= 0x90);
                }
                if (valid)
                {
                    output.Append(value.CStr() + i, length);
                    i += length - 1;
                }
                else
                {
                    char escaped[] = {'\\', 'u', '0', '0', hex[ch >> 4], hex[ch & 15]};
                    output.Append(escaped, sizeof(escaped));
                }
            }
        }
        output.Append("\"");
    }
    inline void String(Text& output, const char* value)
    {
        String(output, Text(value));
    }

    class Json
    {
    public:
        enum class Kind
        {
            Object,
            Array,
            String,
            Number,
            Boolean,
            Null
        };
        struct Range
        {
            Kind Type;
            size_t First;
            size_t Last;
        };

    private:
        const Text& _input;
        size_t _position = 0;
        void Space()
        {
            while (_position < _input.Length() && (_input[_position] == ' ' || _input[_position] == '\t' ||
                                                   _input[_position] == '\r' || _input[_position] == '\n'))
                ++_position;
        }
        bool Take(char ch)
        {
            Space();
            if (_position == _input.Length() || _input[_position] != ch)
                return false;
            ++_position;
            return true;
        }
        static int Hex(char ch)
        {
            return ch >= '0' && ch <= '9'   ? ch - '0'
                   : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
                   : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                            : -1;
        }
        bool HexUnit(unsigned int& unit)
        {
            unit = 0;
            if (_input.Length() - _position < 4)
                return false;
            for (int i = 0; i < 4; ++i)
            {
                const int digit = Hex(_input[_position++]);
                if (digit < 0)
                    return false;
                unit = unit * 16 + static_cast<unsigned int>(digit);
            }
            return true;
        }
        static void CodePoint(Text& value, unsigned int code)
        {
            char bytes[4];
            size_t count;
            if (code < 0x80)
            {
                bytes[0] = static_cast<char>(code);
                count = 1;
            }
            else if (code < 0x800)
            {
                bytes[0] = static_cast<char>(0xC0 | (code >> 6));
                bytes[1] = static_cast<char>(0x80 | (code & 63));
                count = 2;
            }
            else if (code < 0x10000)
            {
                bytes[0] = static_cast<char>(0xE0 | (code >> 12));
                bytes[1] = static_cast<char>(0x80 | ((code >> 6) & 63));
                bytes[2] = static_cast<char>(0x80 | (code & 63));
                count = 3;
            }
            else
            {
                bytes[0] = static_cast<char>(0xF0 | (code >> 18));
                bytes[1] = static_cast<char>(0x80 | ((code >> 12) & 63));
                bytes[2] = static_cast<char>(0x80 | ((code >> 6) & 63));
                bytes[3] = static_cast<char>(0x80 | (code & 63));
                count = 4;
            }
            value.Append(bytes, count);
        }
        bool ReadString(Text* output)
        {
            if (!Take('"'))
                return false;
            while (_position < _input.Length())
            {
                const unsigned char ch = static_cast<unsigned char>(_input[_position++]);
                if (ch == '"')
                    return true;
                if (ch < 32)
                    return false;
                if (ch != '\\')
                {
                    if (output)
                    {
                        const char byte = static_cast<char>(ch);
                        output->Append(&byte, 1);
                    }
                    continue;
                }
                if (_position == _input.Length())
                    return false;
                const char escape = _input[_position++];
                char decoded;
                switch (escape)
                {
                case '"':
                case '\\':
                case '/':
                    decoded = escape;
                    break;
                case 'b':
                    decoded = '\b';
                    break;
                case 'f':
                    decoded = '\f';
                    break;
                case 'n':
                    decoded = '\n';
                    break;
                case 'r':
                    decoded = '\r';
                    break;
                case 't':
                    decoded = '\t';
                    break;
                case 'u':
                {
                    unsigned int code;
                    if (!HexUnit(code))
                        return false;
                    if (code >= 0xD800 && code <= 0xDBFF)
                    {
                        if (_input.Length() - _position < 2 || _input[_position++] != '\\' ||
                            _input[_position++] != 'u')
                            return false;
                        unsigned int second;
                        if (!HexUnit(second) || second < 0xDC00 || second > 0xDFFF)
                            return false;
                        code = 0x10000 + ((code - 0xD800) << 10) + second - 0xDC00;
                    }
                    else if (code >= 0xDC00 && code <= 0xDFFF)
                        return false;
                    if (output)
                        CodePoint(*output, code);
                    continue;
                }
                default:
                    return false;
                }
                if (output)
                    output->Append(&decoded, 1);
            }
            return false;
        }
        bool ReadValue(Range& range, size_t depth)
        {
            if (depth > 64)
                return false;
            Space();
            range.First = _position;
            if (_position == _input.Length())
                return false;
            const char ch = _input[_position];
            if (ch == '"')
            {
                range.Type = Kind::String;
                if (!ReadString(nullptr))
                    return false;
            }
            else if (ch == '{' || ch == '[')
            {
                const bool object = ch == '{';
                range.Type = object ? Kind::Object : Kind::Array;
                ++_position;
                const char close = object ? '}' : ']';
                if (!Take(close))
                {
                    for (;;)
                    {
                        if (object && (!ReadString(nullptr) || !Take(':')))
                            return false;
                        Range child;
                        if (!ReadValue(child, depth + 1))
                            return false;
                        if (Take(close))
                            break;
                        if (!Take(','))
                            return false;
                    }
                }
            }
            else if (ch == 'n' || ch == 't' || ch == 'f')
            {
                const char* word = ch == 'n' ? "null" : ch == 't' ? "true" : "false";
                const size_t count = strlen(word);
                if (count > _input.Length() - _position || memcmp(_input.CStr() + _position, word, count))
                    return false;
                _position += count;
                range.Type = ch == 'n' ? Kind::Null : Kind::Boolean;
            }
            else
            {
                range.Type = Kind::Number;
                if (ch == '-')
                    ++_position;
                if (_position == _input.Length())
                    return false;
                if (_input[_position] == '0')
                    ++_position;
                else
                {
                    if (_input[_position] < '1' || _input[_position] > '9')
                        return false;
                    while (_position < _input.Length() && _input[_position] >= '0' && _input[_position] <= '9')
                        ++_position;
                }
                if (_position < _input.Length() && _input[_position] == '.')
                {
                    const size_t first = ++_position;
                    while (_position < _input.Length() && _input[_position] >= '0' && _input[_position] <= '9')
                        ++_position;
                    if (_position == first)
                        return false;
                }
                if (_position < _input.Length() && (_input[_position] == 'e' || _input[_position] == 'E'))
                {
                    ++_position;
                    if (_position < _input.Length() && (_input[_position] == '+' || _input[_position] == '-'))
                        ++_position;
                    const size_t first = _position;
                    while (_position < _input.Length() && _input[_position] >= '0' && _input[_position] <= '9')
                        ++_position;
                    if (_position == first)
                        return false;
                }
            }
            range.Last = _position;
            return true;
        }

    public:
        explicit Json(const Text& input) : _input(input) {}
        bool Parse(Range& root)
        {
            _position = 0;
            if (!ReadValue(root, 0))
                return false;
            Space();
            return _position == _input.Length();
        }
        bool Find(const Range& object, const char* key, Range& value)
        {
            if (object.Type != Kind::Object)
                return false;
            _position = object.First + 1;
            bool found = false;
            if (Take('}'))
                return false;
            for (;;)
            {
                Text name;
                Range child;
                if (!ReadString(&name) || !Take(':') || !ReadValue(child, 0))
                    return false;
                if (name.Equals(Text(key)))
                {
                    value = child;
                    found = true;
                }
                if (Take('}'))
                    break;
                if (!Take(','))
                    return false;
            }
            return found;
        }
        bool GetString(const Range& value, Text& output)
        {
            if (value.Type != Kind::String)
                return false;
            _position = value.First;
            output.Clear();
            return ReadString(&output);
        }
        bool MemberAt(const Range& object, size_t index, Text& name, Range& value)
        {
            if (object.Type != Kind::Object)
                return false;
            _position = object.First + 1;
            if (Take('}'))
                return false;
            for (size_t i = 0;; ++i)
            {
                name.Clear();
                if (!ReadString(&name) || !Take(':') || !ReadValue(value, 0))
                    return false;
                if (i == index)
                    return true;
                if (Take('}') || !Take(','))
                    return false;
            }
        }
        bool ElementAt(const Range& array, size_t index, Range& value)
        {
            if (array.Type != Kind::Array)
                return false;
            _position = array.First + 1;
            if (Take(']'))
                return false;
            for (size_t i = 0;; ++i)
            {
                if (!ReadValue(value, 0))
                    return false;
                if (i == index)
                    return true;
                if (Take(']') || !Take(','))
                    return false;
            }
        }
        Text Raw(const Range& range) const
        {
            return _input.Substring(range.First, range.Last - range.First);
        }
    };
} // namespace LLMLink

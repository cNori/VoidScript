#pragma once
#include "../TypeInfo.h"
#include <stdint.h>

// Element indices, never byte indices. The instruction supplies the base address;
// cast/rcast and call arguments instead use one register inside [] as a typed address.
struct MemoryRange
{
    using Text = decltype(TypeInfo().Name);
    struct Bound
    {
        bool IsRegister = false;
        size_t Register = 0;
        uint64_t Value = 0;
    };
    Text TypeName;
    Bound Start, End;
    bool ExplicitStart = false;
    static bool ReadBound(const Text& text, Bound& value)
    {
        if (text.IsEmpty())
            return false;
        size_t at = 0;
        uint64_t number = 0;
        if (text[0] == 'r')
        {
            value.IsRegister = true;
            at = 1;
        }
        if (at == text.Length())
            return false;
        for (; at < text.Length(); ++at)
        {
            if (text[at] < '0' || text[at] > '9' || number > (UINT64_MAX - uint64_t(text[at] - '0')) / 10)
                return false;
            number = number * 10 + uint64_t(text[at] - '0');
        }
        if (value.IsRegister)
        {
            if (number > 99 || (text.Length() > 2 && text[1] == '0'))
                return false;
            value.Register = static_cast<size_t>(number);
        }
        else
            value.Value = number;
        return true;
    }
    static bool Parse(const Text& raw, MemoryRange& result)
    {
        if (!strchr(raw.CStr(), '['))
            return false;
        Text text;
        for (size_t i = 0; i < raw.Length(); ++i)
            if (raw[i] != ' ' && raw[i] != '\t' && raw[i] != '\r' && raw[i] != '\n')
                text.Append(raw.CStr() + i, 1);
        size_t open = 0;
        while (open < text.Length() && text[open] != '[')
            ++open;
        if (!open || open == text.Length() || text[text.Length() - 1] != ']')
            return false;
        MemoryRange range;
        range.TypeName = text.Substring(0, open);
        bool first = true;
        for (size_t i = 0; i < range.TypeName.Length(); ++i)
        {
            const char ch = range.TypeName[i];
            if (ch == '.')
            {
                if (first)
                    return false;
                first = true;
                continue;
            }
            if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '_' ||
                  (!first && ch >= '0' && ch <= '9')))
                return false;
            first = false;
        }
        if (first)
            return false;
        Text bounds = text.Substring(open + 1, text.Length() - open - 2);
        size_t split = bounds.Length();
        for (size_t i = 0; i + 1 < bounds.Length(); ++i)
            if (bounds[i] == '.' && bounds[i + 1] == '.')
            {
                split = i;
                break;
            }
        if (split < bounds.Length())
        {
            range.ExplicitStart = true;
            if (!ReadBound(bounds.Substring(0, split), range.Start) ||
                !ReadBound(bounds.Substring(split + 2), range.End))
                return false;
        }
        else if (!ReadBound(bounds, range.End))
            return false;
        if (!range.Start.IsRegister && !range.End.IsRegister && range.End.Value < range.Start.Value)
            return false;
        result = range;
        return true;
    }
};

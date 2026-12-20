#pragma once
#include "../TypeInfo.h"
#include <stdint.h>

namespace AssemblyRegister
{
    using Text = decltype(TypeInfo().Name);
    constexpr size_t Count = 100;
    constexpr size_t Invalid = SIZE_MAX;
    inline bool HasSyntax(const Text& text)
    {
        if (text.Length() < 2 || text[0] != 'r')
            return false;
        for (size_t n = 1; n < text.Length(); ++n)
            if (!VEUtils::IsDigit(text[n]))
                return false;
        return true;
    }
    inline bool TryParse(const Text& text, size_t& index)
    {
        if (!HasSyntax(text))
            return false;
        index = 0;
        for (size_t n = 1; n < text.Length(); ++n)
        {
            index = index * 10 + size_t(text[n] - '0');
            if (index >= Count)
                return false;
        }
        return true;
    }
    inline size_t Parse(const Text& text)
    {
        size_t index;
        return TryParse(text, index) ? index : Invalid;
    }
} // namespace AssemblyRegister

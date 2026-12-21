#pragma once
#include <stdint.h>
#include <string.h>
namespace VoidScriptRuntime
{
    // CPU representation of the VASM binary16 value. Conversion is shared by
    // interpreted and generated code; storage always occupies exactly two bytes.
    struct Half
    {
        uint16_t Bits = 0;
        Half() = default;
        Half(float value) : Bits(Encode(value)) {}
        operator float() const { return Decode(Bits); }
        static float Decode(uint16_t h)
        {
            uint32_t sign = uint32_t(h & 0x8000) << 16, exp = (h >> 10) & 31, frac = h & 1023, bits;
            if (!exp)
            {
                if (!frac)
                    bits = sign;
                else
                {
                    int e = -14;
                    while (!(frac & 1024))
                    {
                        frac <<= 1;
                        --e;
                    }
                    bits = sign | uint32_t(e + 127) << 23 | (frac & 1023) << 13;
                }
            }
            else
                bits = sign | ((exp == 31 ? 255u : exp + 112) << 23) | (frac << 13);
            float result;
            memcpy(&result, &bits, 4);
            return result;
        }

        static uint16_t Encode(float f)
        {
            uint32_t b;
            memcpy(&b, &f, 4);
            const uint32_t sign = (b >> 16) & 0x8000, mant = b & 0x7fffff;
            int exp = int((b >> 23) & 255) - 127 + 15;
            if (((b >> 23) & 255) == 255)
                return uint16_t(sign | 0x7c00 | (mant ? 0x200 : 0));
            if (exp >= 31)
                return uint16_t(sign | 0x7c00);
            uint32_t value = mant, shift = 13;
            if (exp <= 0)
            {
                if (exp < -10)
                    return uint16_t(sign);
                value |= 0x800000;
                shift = uint32_t(14 - exp);
                exp = 0;
            }
            uint32_t rounded = value >> shift, remainder = value & ((1u << shift) - 1), halfway = 1u << (shift - 1);
            if (remainder > halfway || (remainder == halfway && (rounded & 1)))
                ++rounded;
            if (rounded == 1024 && exp)
            {
                rounded = 0;
                ++exp;
            }
            return uint16_t(sign | (uint32_t(exp) << 10) | rounded);
        }

    };
    static_assert(sizeof(Half)==2,"binary16 storage must occupy two bytes");
}

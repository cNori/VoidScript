#include "WildcardValue.h"
#include "Interpreter.h"
#include "CompositeValue.h"
#include "../ASM/MemoryLayout.h"
#include "../Graph/Variable.h"
#include "../Graph/Containers.h"
#include "../ASM/Validator.h"
#include "../ASM/Optimizer.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <errno.h>
#include <limits.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

#include "Internal/InterpreterValues.h"
namespace VoidScriptRuntime
{
    namespace InterpreterDetail
    {
        auto Floating(Scalar t) -> bool
        {
            return t == Scalar::F16 || t == Scalar::F32 || t == Scalar::F64;
        }

        auto Signed(Scalar t) -> bool
        {
            return t == Scalar::I8 || t == Scalar::I16 || t == Scalar::I32 || t == Scalar::I64;
        }

        auto Mask(Scalar t) -> uint64_t
        {
            const size_t size = Interpreter::ScalarSize(t);
            return size && size < 8 ? (uint64_t(1) << (size * 8)) - 1 : UINT64_MAX;
        }

        auto Integer(const RegisterWord& v) -> int64_t
        {
            uint64_t bits = v.Bits & Mask(v.Type);
            const size_t width = Interpreter::ScalarSize(v.Type) * 8;
            if (Signed(v.Type) && width < 64 && width && (bits & (uint64_t(1) << (width - 1))))
                bits |= ~Mask(v.Type);
            int64_t result;
            memcpy(&result, &bits, 8);
            return result;
        }

        auto FromHalf(uint16_t h) -> float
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

        auto ToHalf(float f) -> uint16_t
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

        auto Number(const RegisterWord& v) -> double
        {
            if (v.Type == Scalar::F64)
            {
                double f;
                memcpy(&f, &v.Bits, 8);
                return f;
            }
            if (v.Type == Scalar::F32)
            {
                float f;
                const uint32_t bits = uint32_t(v.Bits);
                memcpy(&f, &bits, 4);
                return f;
            }
            if (v.Type == Scalar::F16)
                return FromHalf(uint16_t(v.Bits));
            return Signed(v.Type) ? double(Integer(v)) : double(v.Bits & Mask(v.Type));
        }

        auto Real(double value, Scalar type) -> RegisterWord
        {
            RegisterWord result;
            result.Type = type;
            if (type == Scalar::F64)
                memcpy(&result.Bits, &value, 8);
            else
            {
                float f = static_cast<float>(value);
                if (type == Scalar::F16)
                    result.Bits = ToHalf(f);
                else
                    memcpy(&result.Bits, &f, 4);
            }
            return result;
        }

        auto Truth(const RegisterWord& v) -> bool
        {
            return Floating(v.Type) ? Number(v) != 0 : (v.Bits & Mask(v.Type)) != 0;
        }

        auto SyncNoOp() -> void
        {
#if defined(_MSC_VER)
            __nop();
#elif defined(__i386__) || defined(__x86_64__) || defined(__aarch64__) || defined(__arm__)
            __asm__ __volatile__("nop");
#endif
        }

        auto Nearest(double n) -> double
        {
            if (!isfinite(n) || n == 0)
                return n;
            const double low = floor(n), d = n - low;
            double r = d < 0.5 ? low : d > 0.5 ? low + 1 : fmod(low, 2) == 0 ? low : low + 1;
            return r == 0 ? copysign(0.0, n) : r;
        }

        auto NativeScalar(const CallParameter& p) -> Scalar
        {
            if (p.Pass == Passing::ReferenceResult)
                return Scalar::Pointer;
            if (!p.NativeType)
                return p.AssemblyType ? Interpreter::ScalarType(*p.AssemblyType) : Scalar::Unset;
            const auto& layers = p.NativeType->Layers;
            size_t i = 0;
            while (i < layers.Count &&
                   (layers[i].Type == VE_Reflect::Kind::LValueReference ||
                    layers[i].Type == VE_Reflect::Kind::RValueReference || layers[i].Type == VE_Reflect::Kind::Alias))
                ++i;
            if (i == layers.Count)
                return Scalar::Unset;
            const auto kind = layers[i].Type;
            if (kind == VE_Reflect::Kind::Enum)
                return p.AssemblyType ? Interpreter::ScalarType(*p.AssemblyType) : Scalar::Unset;
            if (kind == VE_Reflect::Kind::Pointer)
                return Scalar::Pointer;
            if (kind == VE_Reflect::Kind::Boolean)
                return Scalar::Boolean;
            if (kind == VE_Reflect::Kind::Float)
                return p.Size == 8   ? Scalar::F64
                       : p.Size == 4 ? Scalar::F32
                       : p.Size == 2 ? Scalar::F16
                                     : Scalar::Opaque;
            const bool sign = kind == VE_Reflect::Kind::Signed;
            if (sign || kind == VE_Reflect::Kind::Unsigned || kind == VE_Reflect::Kind::Enum)
            {
                if (p.Size == 1)
                    return sign ? Scalar::I8 : Scalar::U8;
                if (p.Size == 2)
                    return sign ? Scalar::I16 : Scalar::U16;
                if (p.Size == 4)
                    return sign ? Scalar::I32 : Scalar::U32;
                if (p.Size == 8)
                    return sign ? Scalar::I64 : Scalar::U64;
            }
            return Scalar::Opaque;
        }

        auto Literal(const char* text, RegisterWord& value) -> bool
        {
            if (!text || !*text)
                return false;
            if (!strcmp(text, "null"))
            {
                value = {0, Scalar::Pointer};
                return true;
            }
            if (!strcmp(text, "true") || !strcmp(text, "false"))
            {
                value = {uint64_t(!strcmp(text, "true")), Scalar::I32};
                return true;
            }
            if (text[0] == '\'' && text[1])
            {
                size_t i = 1;
                unsigned ch = static_cast<unsigned char>(text[i++]);
                if (ch == '\\')
                {
                    switch (text[i++])
                    {
                    case 'n':
                        ch = '\n';
                        break;
                    case 'r':
                        ch = '\r';
                        break;
                    case 't':
                        ch = '\t';
                        break;
                    case '0':
                        ch = 0;
                        break;
                    case '\\':
                        ch = '\\';
                        break;
                    case '\'':
                        ch = '\'';
                        break;
                    default:
                        return false;
                    }
                }
                if (text[i] != '\'' || text[i + 1])
                    return false;
                value = {ch, Scalar::U8};
                return true;
            }
            if (!(text[0] >= '0' && text[0] <= '9') && text[0] != '-' && text[0] != '+')
                return false;
            const bool hex =
                (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) ||
                ((text[0] == '-' || text[0] == '+') && text[1] == '0' && (text[2] == 'x' || text[2] == 'X'));
            bool real = false;
            for (const char* p = text; *p; ++p)
                if (*p == '.' || (!hex && (*p == 'e' || *p == 'E')))
                    real = true;
            const size_t length = strlen(text);
            if (!hex && length && (text[length - 1] == 'f' || text[length - 1] == 'd' || text[length - 1] == 'h'))
                real = true;
            if (real)
            {
                char* end = nullptr;
                errno = 0;
                const double f = VEUtils::ParseDouble(text, &end);
                if (end == text || errno == ERANGE)
                    return false;
                Scalar type = Scalar::F64;
                if (*end == 'f' && !end[1])
                    type = Scalar::F32;
                else if (*end == 'h' && !end[1])
                    type = Scalar::F16;
                else if ((*end == 'd' && !end[1]) || !*end)
                {
                }
                else
                    return false;
                value = Real(f, type);
                return true;
            }
            const bool negative = *text == '-';
            const char* digits = (*text == '-' || *text == '+') ? text + 1 : text;
            int base = 10;
            if (digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X'))
            {
                base = 16;
                digits += 2;
            }
            else if (digits[0] == '0' && (digits[1] == 'b' || digits[1] == 'B') &&
                     (digits[2] == '0' || digits[2] == '1'))
            {
                base = 2;
                digits += 2;
            }
            char* end = nullptr;
            errno = 0;
            uint64_t bits = strtoull(digits, &end, base);
            if (end == digits || errno == ERANGE)
                return false;
            Scalar type = Scalar::I32;
            if (!strcmp(end, "sb"))
                type = Scalar::I8;
            else if (!strcmp(end, "b"))
                type = Scalar::U8;
            else if (!strcmp(end, "s"))
                type = Scalar::I16;
            else if (!strcmp(end, "us"))
                type = Scalar::U16;
            else if (!strcmp(end, "i") || !*end)
                type =
                    (!*end && bits > INT32_MAX) ? (bits <= UINT32_MAX && hex ? Scalar::U32 : Scalar::I64) : Scalar::I32;
            else if (!strcmp(end, "u"))
                type = Scalar::U32;
            else if (!strcmp(end, "l"))
                type = Scalar::I64;
            else if (!strcmp(end, "ul"))
                type = Scalar::U64;
            else
                return false;
            value = {negative ? uint64_t(0) - bits : bits, type};
            value.Bits &= Mask(type);
            return true;
        }

    } // namespace InterpreterDetail
    using namespace InterpreterDetail;
    Scalar Interpreter::ScalarType(const TypeInfo& t)
    {
        if (t.IsArray())
            return Scalar::Opaque;
        using K = TypeInfo::Kind;
        if (t.Type == K::Enum && t.SymbolId)
            if (const auto* enumeration =
                    dynamic_cast<const EnumDeclaration*>(reinterpret_cast<const IContainer*>(t.SymbolId)))
                return ScalarType(enumeration->UnderlyingType);
        switch (t.Type)
        {
        case K::Double:
            return Scalar::F64;
        case K::Float:
            return Scalar::F32;
        case K::Half:
            return Scalar::F16;
        case K::SignedLong:
            return Scalar::I64;
        case K::UnsignedLong:
            return Scalar::U64;
        case K::SignedInt:
            return Scalar::I32;
        case K::UnsignedInt:
            return Scalar::U32;
        case K::SignedShort:
            return Scalar::I16;
        case K::UnsignedShort:
        case K::CharShort:
            return Scalar::U16;
        case K::SignedByte:
            return Scalar::I8;
        case K::UnsignedByte:
        case K::CharByte:
            return Scalar::U8;
        case K::Event:
        case K::Pointer:
            return Scalar::Pointer;
        case K::Boolean:
            return Scalar::Boolean;
        case K::Graph:
            return Scalar::Opaque;
        case K::Interface:
            return Scalar::Pointer;
        default:
            return t.Name.Equals(Text("bool")) ? Scalar::Boolean : Scalar::Opaque;
        }
    }
    size_t Interpreter::ScalarSize(Scalar t)
    {
        switch (t)
        {
        case Scalar::I8:
        case Scalar::U8:
        case Scalar::Boolean:
            return 1;
        case Scalar::I16:
        case Scalar::U16:
        case Scalar::F16:
            return 2;
        case Scalar::I32:
        case Scalar::U32:
        case Scalar::F32:
            return 4;
        case Scalar::I64:
        case Scalar::U64:
        case Scalar::F64:
            return 8;
        case Scalar::Pointer:
            return sizeof(void*);
        default:
            return 0;
        }
    }

} // namespace VoidScriptRuntime

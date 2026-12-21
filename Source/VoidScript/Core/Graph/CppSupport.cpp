#include "Internal/CppSupport.h"
namespace VoidScriptCppDetail
{
    auto Number(size_t n) -> Text
    {
        char value[32];
        snprintf(value, sizeof(value), "%llu", static_cast<unsigned long long>(n));
        return Text(value);
    }

    auto operator+(const Text& a, const Text& b) -> Text
    {
        Text result = a;
        result.Append(b);
        return result;
    }

    auto operator+(const Text& a, const char* b) -> Text
    {
        Text result = a;
        result.Append(b);
        return result;
    }

    auto operator+(const char* a, const Text& b) -> Text
    {
        Text result(a);
        result.Append(b);
        return result;
    }

    auto Name(const Text& source) -> Text
    {
        Text result;
        for (size_t i = 0; i < source.Length(); ++i)
        {
            unsigned char c = static_cast<unsigned char>(source[i]);
            if (VEUtils::IsLetterOrDigit(c) || c == '_')
                result.Append(reinterpret_cast<const char*>(&c), 1);
            else
            {
                char escaped[5];
                snprintf(escaped, sizeof(escaped), "_%02X", c);
                result.Append(escaped);
            }
        }
        return result;
    }

    auto Exec(const TypeInfo& t) -> bool
    {
        return t.Name.Equals(Text("exec"));
    }

    auto Normalize(K t) -> K
    {
        return t == K::CharByte ? K::UnsignedByte : t == K::CharShort ? K::UnsignedShort : t;
    }

    auto Mask(K t) -> uint32_t
    {
        return t == K::Unresolved ? 1u : 1u << static_cast<unsigned>(Normalize(t == K::Boolean ? K::SignedInt : t));
    }

    auto Single(uint32_t mask) -> K
    {
        if (!mask || (mask & (mask - 1)))
            return K::Unresolved;
        for (unsigned i = 1; i < 32; ++i)
            if (mask == (1u << i))
                return static_cast<K>(i);
        return K::Unresolved;
    }

    auto ScalarName(K t) -> const char*
    {
        switch (t)
        {
        case K::Half:
            return "VoidScriptRuntime::Half";
        case K::Double:
            return "double";
        case K::Float:
            return "float";
        case K::SignedLong:
            return "int64_t";
        case K::UnsignedLong:
            return "uint64_t";
        case K::SignedInt:
            return "int32_t";
        case K::UnsignedInt:
            return "uint32_t";
        case K::SignedShort:
            return "int16_t";
        case K::UnsignedShort:
        case K::CharShort:
            return "uint16_t";
        case K::SignedByte:
            return "int8_t";
        case K::UnsignedByte:
        case K::CharByte:
            return "uint8_t";
        case K::Boolean:
            return "bool";
        case K::Pointer:
            return "void*";
        default:
            return nullptr;
        }
    }

    auto Floating(K t) -> bool
    {
        return t == K::Half || t == K::Float || t == K::Double;
    }

    auto Unsigned(K t) -> const char*
    {
        switch (Normalize(t))
        {
        case K::SignedByte:
        case K::UnsignedByte:
            return "uint8_t";
        case K::SignedShort:
        case K::UnsignedShort:
            return "uint16_t";
        case K::SignedLong:
        case K::UnsignedLong:
            return "uint64_t";
        default:
            return "uint32_t";
        }
    }

    auto Cast(const char* type, const Text& value) -> Text
    {
        Text s("static_cast<");
        s.Append(type);
        s.Append(">(");
        s.Append(value.CStr());
        s.Append(")");
        return s;
    }

    auto Binary(const Text& a, const char* op, const Text& b) -> Text
    {
        Text s("(");
        s.Append(a.CStr());
        s.Append(op);
        s.Append(b.CStr());
        s.Append(")");
        return s;
    }

    auto NativeName(const IContainer* container) -> Text
    {
        if (container)
            for (const auto& section : container->Attributes)
                for (const auto& attr : section.Attributes)
                    if (attr.Name.Equals(Text("NativeCppType")))
                        for (const auto& token : attr.Arguments)
                            if (token.text.Length() > 1 && token.text[0] == '"')
                                return token.text.Substring(1, token.text.Length() - 2);
        return {};
    }

} // namespace VoidScriptCppDetail

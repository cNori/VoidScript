#pragma once
#include "WildcardValue.h"
#include "FormatArray.h"
#include "../Reflection/VE_RuntimeObject.h"
#include "../Reflection/VE_Graph.h"
#include <string.h>
namespace VoidScriptRuntime
{
    inline bool ScalarEquals(VE_TypeInfo::Kind kind, size_t size, const void* a, const void* b)
    {
        if (kind == VE_TypeInfo::Kind::Float)
        {
            float x, y;
            memcpy(&x, a, 4);
            memcpy(&y, b, 4);
            return x == y;
        }
        if (kind == VE_TypeInfo::Kind::Double)
        {
            double x, y;
            memcpy(&x, a, 8);
            memcpy(&y, b, 8);
            return x == y;
        }
        return memcmp(a, b, size) == 0;
    }
    inline bool NativeValueEquals(const VE_TypeInfo& type, const void* a, const void* b)
    {
        const auto* custom = type.FindNode("Equles");
        if (custom && custom->NativeInvoke && !custom->InstanceMethod && custom->Parameters.Count == 3)
        {
            bool result = false;
            void* args[] = {const_cast<void*>(a), const_cast<void*>(b), &result};
            if (!custom->NativeInvoke(nullptr, args, 3))
                abort();
            return result;
        }
        using K = VE_TypeInfo::Kind;
        if (type.Type == K::Wildcard)
        {
            bool result = false;
            if (!static_cast<const WildcardValue*>(a)->TryEquals(*static_cast<const WildcardValue*>(b), result))
                abort();
            return result;
        }
        if (type.Type == K::Graph)
        {
            using View = VE_RuntimeObject<VE_Graph<char>>;
            void** x = nullptr;
            void** y = nullptr;
            memcpy(&x, static_cast<const char*>(a) + offsetof(View, __Data), sizeof(x));
            memcpy(&y, static_cast<const char*>(b) + offsetof(View, __Data), sizeof(y));
            if (!x || !*x)
                x = nullptr;
            if (!y || !*y)
                y = nullptr;
            return x == y;
        }
        if (type.Type == K::Array)
        {
            const auto& x = *static_cast<const FormatArrayData*>(a);
            const auto& y = *static_cast<const FormatArrayData*>(b);
            if (x.Count != y.Count)
                return false;
            if (!type.Element)
                abort();
            for (size_t n = 0; n < x.Count; ++n)
                if (!NativeValueEquals(*type.Element,
                                       static_cast<const char*>(x.Data) + n * type.Element->Size,
                                       static_cast<const char*>(y.Data) + n * type.Element->Size))
                    return false;
            return true;
        }
        if (type.Flags & VE_TypeInfo::Union)
            return memcmp(a, b, type.Size) == 0;
        if (type.Type == K::Struct || type.Type == K::Group)
        {
            for (const auto& field : type.Fields)
            {
                if (!field.HasOffset || !field.Value.Type)
                    abort();
                if (!NativeValueEquals(*field.Value.Type,
                                       static_cast<const char*>(a) + field.Offset,
                                       static_cast<const char*>(b) + field.Offset))
                    return false;
            }
            return true;
        }
        return ScalarEquals(type.Type, type.Size, a, b);
    }
    template <class T> auto ValueEquals(const T& a, const T& b, int) -> decltype(T::GetTypeInfo(), bool())
    {
        return NativeValueEquals(T::GetTypeInfo(), &a, &b);
    }
    template <class T> bool ValueEquals(const T& a, const T& b, ...)
    {
        return a == b;
    }
    inline bool ValueEquals(const WildcardValue& a, const WildcardValue& b, int)
    {
        bool value = false;
        if (!a.TryEquals(b, value))
            abort();
        return value;
    }
    template <class T, size_t N> bool ValueEquals(const FormatArray<T, N>& a, const FormatArray<T, N>& b, int)
    {
        if (a.Count != b.Count)
            return false;
        for (size_t n = 0; n < a.Count; ++n)
            if (!ValueEquals(a[n], b[n], 0))
                return false;
        return true;
    }
} // namespace VoidScriptRuntime

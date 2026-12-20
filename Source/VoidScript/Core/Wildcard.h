#pragma once
#include "TypeInfo.h"

// Resolution belongs to a pin occurrence, never to the shared declaration.
// Runtime means the caller itself has an erased value; its payload type cannot
// be replaced by a compile-time guess.
struct WildcardBinding
{
    enum class Mode
    {
        Unbound,
        Specialized,
        Runtime
    };
    VEUtils::String Pin;
    Mode Resolution = Mode::Unbound;
    TypeInfo ValueType;

    static bool Resolve(const TypeInfo& declared, const TypeInfo& actual, WildcardBinding& result)
    {
        if (!declared.IsWildcard() || actual.Name.IsEmpty())
            return false;
        if (!declared.ArrayShape.IsEmpty() && !declared.ArrayShape.Equals(actual.ArrayShape))
            return false;
        WildcardBinding next;
        next.Pin = result.Pin;
        next.ValueType = actual;
        next.Resolution = actual.IsWildcard()                                                       ? Mode::Runtime
                          : actual.Type == TypeInfo::Kind::Unresolved || actual.IsGenericCategory() ? Mode::Unbound
                                                                                                    : Mode::Specialized;
        result = static_cast<WildcardBinding&&>(next);
        return true;
    }
    static bool SameType(const TypeInfo& a, const TypeInfo& b)
    {
        if (a.Type != b.Type || !a.Name.Equals(b.Name) || !a.ArrayShape.Equals(b.ArrayShape))
            return false;
        if (a.Format && b.Format && !a.Format->Nodes[a.Format->Root].Key.Equals(b.Format->Nodes[b.Format->Root].Key))
            return false;
        if (a.SymbolId && b.SymbolId && a.SymbolId != b.SymbolId)
            return false;
        return a.NativeSymbol == b.NativeSymbol && a.NativeSize == b.NativeSize &&
               a.NativeAlignment == b.NativeAlignment;
    }
};

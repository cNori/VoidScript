#pragma once
#include "../Graph/Containers.h"

// Parsed compile-time data only. Project files are never executed.
struct VoidProjectSettings
{
    using Text = VEUtils::String;
    template <class T> using Array = VEUtils::Array<T>;
    enum class Kind
    {
        String,
        Strings,
        Defines,
        Unsigned,
        Boolean
    };
    struct Pair
    {
        Text Name, Value;
    };
    struct Setting
    {
        Text Name, String;
        Kind Type = Kind::String;
        uint64_t Number = 0;
        bool Boolean = false, HasInitializer = false;
        Array<Text> Strings;
        Array<Pair> Pairs;
        Source::Anchor Declaration;
    };
    Source Syntax;
    Array<Setting> Fields;
    VOID_SCRIPT_CORE_API const Setting* Find(const char* name) const;
    static VOID_SCRIPT_CORE_API bool CreateDefault(Text& source, Text& error);
    VOID_SCRIPT_CORE_API bool Parse(const Text& text, Text& error);
};
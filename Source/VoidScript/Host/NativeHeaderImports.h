#pragma once
#include "ProjectConfiguration.h"
#include "../Core/Text/Source.h"
namespace VoidScriptHost
{
    // Native includes are reflected and compiled before declarations enter lookup.
    class NativeHeaderImports
    {
    public:
        static bool Load(const ProjectConfiguration::Snapshot&, const String& header, Source&, String& error);
    };
} // namespace VoidScriptHost

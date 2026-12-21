#pragma once
#include "../Export.h"
#include "NativeModule.h"
namespace VoidScriptRuntime
{
    // Linked by Flax.Build. No source loading, compiler process or DLL loader.
    struct CookedEntry
    {
        enum class Argument
        {
            None,
            Float,
            Pointer,
            Status
        };
        const char* Name;
        Argument Input;
    };
    struct CookedProgram
    {
        const char* Owner;
        const VE_NativeModule* Module;
        const CookedEntry* Entries;
        size_t EntryCount;
        bool IsGraph;
    };
    VOID_SCRIPT_CORE_API const CookedProgram* GetCookedPrograms(size_t& count);
} // namespace VoidScriptRuntime

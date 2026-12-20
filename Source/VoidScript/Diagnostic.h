#pragma once

#include "Core/VEUtils.h"
#include "Core/Export.h"

class Diagnostic
{
    static thread_local VEUtils::Array<VEUtils::String> Massanges;

public:
    static VOID_SCRIPT_CORE_API size_t Count() noexcept;
    static VOID_SCRIPT_CORE_API const VEUtils::String& Get(size_t index) noexcept;
    static VOID_SCRIPT_CORE_API void Clear() noexcept;
    static VOID_SCRIPT_CORE_API void Write(VEUtils::String& massange);
};

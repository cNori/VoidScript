#pragma once
#include "../Export.h"
#include <stdint.h>
namespace VoidScriptRuntime
{
    enum class ChipExecution : uint32_t
    {
        Empty,
        Ready,
        Yielded,
        BudgetExhausted,
        Completed,
        Failed
    };
    // Trusted-side boundary for parameter-only programs. Handles and engine
    // objects are never exposed to the restricted instruction runner.
    class VOID_SCRIPT_CORE_API ChipRuntime
    {
    public:
        static void* Create(const void* utf8Source, uint64_t count, uint32_t maxProgramBytes);
        static void Destroy(void* program);
        static bool SetBool(void* program, uint32_t pin, bool input);
        static bool SetFloat(void* program, uint32_t pin, float input);
        static bool GetFloat(void* program, uint32_t pin, float& result);
        static ChipExecution Step(void* program, uint32_t budget);
        // Borrowed text, valid until the next operation on this program.
        static const char* LastError(void* program);
    };
} // namespace VoidScriptRuntime

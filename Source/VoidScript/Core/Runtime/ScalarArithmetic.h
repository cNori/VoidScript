#pragma once
#include "Interpreter.h"
namespace VoidScriptRuntime
{
    // Shared trusted/restricted VM arithmetic; no host calls or memory access.
    VOID_SCRIPT_CORE_API ExecutionError EvaluateScalar(AssemblyInstruction::TypeKind kind,
                                                       RegisterWord a,
                                                       RegisterWord b,
                                                       bool unary,
                                                       RegisterWord& out,
                                                       size_t& operand);
} // namespace VoidScriptRuntime

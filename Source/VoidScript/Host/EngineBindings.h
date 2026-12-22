#pragma once
#include "../Core/Runtime/NativeBindings.h"
namespace VoidScriptHost
{
    // The module contains the real Flax declarations, not a script-specific adapter.
    class VOID_SCRIPT_CORE_API EngineBindings
    {
    public:
        static const char* Source();
        static ::Source Compose(const ::Source& source, bool compilerDefaults);
        static bool Project(::Source&, AssemblyProgram::Text& error);
        static const VE_Reflect::Function* ResolveNative(const AssemblyProgram::Callee&, AssemblyProgram::Text& error);
        static bool Link(const AssemblyProgram&, VoidScriptRuntime::CallBindings&, AssemblyProgram::Text& error);
    };
} // namespace VoidScriptHost

#pragma once
#include "Core/Runtime/NativeBindings.h"
extern "C" const VE_Reflect::Module* VE_Reflect_Get_RuntimeReflection();
static VoidScriptRuntime::NativeBindings& ValidationNativeBindings()
{
    static VoidScriptRuntime::NativeBindings bindings;static bool initialized=false;
    if(!initialized){bindings.AddModule(*VE_Reflect_Get_RuntimeReflection());initialized=true;}return bindings;
}
static const VE_Reflect::Function* ValidationNativeResolver(void*,const AssemblyProgram::Callee& callee,AssemblyProgram::Text& error)
{
    VoidScriptRuntime::NativeBindingDiagnostic diagnostic;auto& bindings=ValidationNativeBindings();const auto* function=bindings.Resolve(callee,diagnostic);if(!function)error=bindings.Describe(diagnostic);return function;
}

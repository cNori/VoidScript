#include "EngineBindings.h"
extern "C" const VE_Reflect::Module* VE_Reflect_Get_FlaxRender2D();
extern "C" const char* VE_VoidScript_Source_FlaxRender2D();
namespace VoidScriptHost
{
namespace
{
VoidScriptRuntime::NativeBindings& Catalogue()
{
    struct Holder
    {
        VoidScriptRuntime::NativeBindings Bindings;
        Holder(){Bindings.AddModule(*VE_Reflect_Get_FlaxRender2D(),nullptr,nullptr,"FlaxEngine");}
    };
    static Holder holder;return holder.Bindings;
}
}
const char* EngineBindings::Source() { return VE_VoidScript_Source_FlaxRender2D(); }
bool EngineBindings::Project(::Source& source,AssemblyProgram::Text& error) { return Catalogue().Project(source,error); }
const VE_Reflect::Function* EngineBindings::ResolveNative(const AssemblyProgram::Callee& callee,AssemblyProgram::Text& error)
{
    auto& catalogue=Catalogue(); VoidScriptRuntime::NativeBindingDiagnostic diagnostic;
    const auto* result=catalogue.Resolve(callee,diagnostic);
    if(!result)error=catalogue.Describe(diagnostic);
    return result;
}
bool EngineBindings::Link(const AssemblyProgram& program,VoidScriptRuntime::CallBindings& bindings,AssemblyProgram::Text& error)
{
    auto& catalogue=Catalogue(); VoidScriptRuntime::NativeBindingDiagnostic diagnostic;
    if(catalogue.Link(program,bindings,diagnostic)) return true;
    error=catalogue.Describe(diagnostic); return false;
}
}

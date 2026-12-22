#include "EngineBindings.h"
#include "../Core/StandardLibrary.h"
extern "C" const VE_Reflect::Module* VE_Reflect_Get_FlaxRender2D();
extern "C" const char* VE_VoidScript_Source_FlaxRender2D();
extern "C" const VE_Reflect::Module* VE_Reflect_Get_RuntimeReflection();
extern "C" const char* VE_VoidScript_Source_RuntimeReflection();
namespace VoidScriptHost
{
    namespace
    {
        VoidScriptRuntime::NativeBindings& Catalogue()
        {
            struct Holder
            {
                VoidScriptRuntime::NativeBindings Bindings;
                Holder()
                {
                    Bindings.AddModule(*VE_Reflect_Get_FlaxRender2D(), nullptr, nullptr, "FlaxEngine");
                    Bindings.AddModule(*VE_Reflect_Get_RuntimeReflection());
                }
            };
            static Holder holder;
            return holder.Bindings;
        }
    } // namespace
    const char* EngineBindings::Source()
    {
        static const AssemblyProgram::Text source = []()
        {
            AssemblyProgram::Text text(VE_VoidScript_Source_FlaxRender2D());
            text.Append("\n");
            text.Append(VE_VoidScript_Source_RuntimeReflection());
            return text;
        }();
        return source.CStr();
    }
    ::Source EngineBindings::Compose(const ::Source& source, bool compilerDefaults)
    {
        ::Source declarations;
        declarations.Parshe(AssemblyProgram::Text(Source()));
        auto& catalogue = Catalogue();
        const auto mark = [&](auto&& self, const ::Source::Anchor& anchor) -> void
        {
            if (auto* declaration = dynamic_cast<IContainer*>(anchor.Get()))
            {
                declaration->NativeCatalogue = &catalogue;
                for (const auto& child : declaration->Declarations)
                    self(self, child);
                for (const auto& member : declaration->Properties)
                    if (const auto* property = dynamic_cast<const PropertyDeclaration*>(member.Get()))
                    {
                        self(self, property->Getter);
                        self(self, property->Setter);
                    }
            }
        };
        for (const auto& anchor : declarations.Anchors)
            mark(mark, anchor);
        return StandardLibrary::Compose(source, declarations, compilerDefaults);
    }

    bool EngineBindings::Project(::Source& source, AssemblyProgram::Text& error)
    {
        return Catalogue().Project(source, error);
    }
    const VE_Reflect::Function* EngineBindings::ResolveNative(const AssemblyProgram::Callee& callee,
                                                              AssemblyProgram::Text& error)
    {
        auto& catalogue = Catalogue();
        VoidScriptRuntime::NativeBindingDiagnostic diagnostic;
        const auto* result = catalogue.Resolve(callee, diagnostic);
        if (!result)
            error = catalogue.Describe(diagnostic);
        return result;
    }
    bool EngineBindings::Link(const AssemblyProgram& program,
                              VoidScriptRuntime::CallBindings& bindings,
                              AssemblyProgram::Text& error)
    {
        auto& catalogue = Catalogue();
        VoidScriptRuntime::NativeBindingDiagnostic diagnostic;
        if (catalogue.Link(program, bindings, diagnostic))
            return true;
        error = catalogue.Describe(diagnostic);
        return false;
    }
} // namespace VoidScriptHost

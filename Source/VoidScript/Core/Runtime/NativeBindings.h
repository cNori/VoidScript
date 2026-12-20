#pragma once
#include "CallBindings.h"
#include "../Graph/Containers.h"

namespace VoidScriptRuntime
{
    enum class NativeBindingError
    {
        None,
        InvalidExternal,
        InvalidExternalSignature,
        MissingDeclaration,
        NoMatchingSignature,
        AmbiguousSignature,
        UnsupportedSignature,
        RegisterFailed
    };
    struct NativeBindingDiagnostic
    {
        NativeBindingError Error = NativeBindingError::None;
        CallError Registration = CallError::None;
        const AssemblyProgram::Callee* Callee = nullptr;
        const VE_Reflect::Function* Closest = nullptr;
        size_t Candidates = 0, Matches = 0;
    };
    // Compiler-generated modules supply the unchecked native bridges. This catalogue
    // only selects an exact ABI; it never implements conversions or boxes values.
    // Descriptors/source must outlive linked VMs; configure before concurrent readers.
    class NativeBindings
    {
    public:
        using Text = AssemblyProgram::Text;
        using Strings = VEUtils::Array<Text>;
        using Pins = VEUtils::Array<const VariableDeclaration*>;

    private:
        struct Entry
        {
            const VE_Reflect::Module* Module;
            Text NativeOwner, ScriptOwner, GlobalNamespace;
        };
        VEUtils::Array<Entry> _modules;
        Text Name(const Entry&, const VE_Reflect::Function&) const;

    public:
        VOID_SCRIPT_CORE_API void AddModule(const VE_Reflect::Module&,
                                            const char* nativeOwner = nullptr,
                                            const char* scriptOwner = nullptr,
                                            const char* cppGlobalDefaultNamespaceOverride = nullptr);
        VOID_SCRIPT_CORE_API const VE_Reflect::Function* Find(const char* unambiguousName) const;
        VOID_SCRIPT_CORE_API bool Project(Source&, Text& error) const;
        VOID_SCRIPT_CORE_API const VE_Reflect::Function* Resolve(const AssemblyProgram::Callee&,
                                                                 NativeBindingDiagnostic&) const;
        VOID_SCRIPT_CORE_API bool Link(const AssemblyProgram&, CallBindings&, NativeBindingDiagnostic&) const;
        VOID_SCRIPT_CORE_API Text Describe(const NativeBindingDiagnostic&) const;
    };
} // namespace VoidScriptRuntime

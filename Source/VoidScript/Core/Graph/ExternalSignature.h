#pragma once
#include "../ASM/Program.h"

// Native externals describe a concrete ABI. Source templates must never become
// native templates merely because overload resolution captured a call-site type.
struct ExternalSignature
{
    using Text = AssemblyProgram::Text;
    static bool IsCpp(const NodeDeclaration& declaration)
    {
        // An implemented property is a node-body expansion. Its External
        // annotation records the binding provenance; its visible native read
        // node supplies the actual external call boundary.
        if (declaration.Accessor != NodeDeclaration::AccessorKind::None && declaration.HasUnboundBody) return false;
        for (const auto& section : declaration.Attributes)
            for (const auto& attribute : section.Attributes)
                if (attribute.Name.Equals(Text("External")))
                    for (const auto& token : attribute.Arguments)
                    {
                        if (token.IsTrivia())
                            continue;
                        if (token.text.Equals(Text("\"C++\"")))
                            return true;
                        break;
                    }
        return false;
    }
    static bool Validate(const NodeDeclaration& declaration, Text& error)
    {
        if (!IsCpp(declaration))
            return true;
        for (size_t i = 0; i < declaration.Pins.Count(); ++i)
        {
            const auto* pin = declaration.GetPin(i);
            if (!pin)
                continue;
            const auto& type = pin->DeclaredType;
            const char* reason = nullptr;
            if (type.Name.Equals(Text("exec")))
                reason = "exec pins are not native data parameters";
            else if (type.IsWildcard())
                reason = "Wildcard parameters are not allowed";
            else if (type.IsGenericCategory())
                reason = "generic type categories require a concrete type";
            else if (type.IsArray())
                reason = "array parameters are not allowed in C++ bindings (including fixed extents)";
            if (reason)
            {
                error = Text("C++ external '");
                error.Append(declaration.Name.CStr());
                error.Append("', parameter '");
                error.Append(pin->Name.CStr());
                error.Append("': ");
                error.Append(reason);
                error.Append(". Declare a fully concrete native signature.");
                return false;
            }
        }
        return true;
    }
};

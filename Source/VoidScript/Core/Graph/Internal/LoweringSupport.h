#pragma once
#include "../Lowering.h"
#include "../Lookup.h"
#include "../../ASM/AssemblyIndex.h"
#include "../../ASM/Register.h"
#include <stdio.h>

namespace VoidScriptLoweringDetail
{

    using Text = AssemblyProgram::Text;
    using I = AssemblyInstruction;

    bool Immediate(const Text& text);
    Text QualifiedContainer(const Source* source, const IContainer& target);
    Text NumberName(const char* prefix, size_t number);
    Text Tokens(const decltype(VariableDeclaration().TypeTokens)& tokens);

    NodeLowerer::ErrorPosition ValidationPosition(const NodeDeclaration& declaration,
                                                  const AssemblyProgram& program,
                                                  const AssemblyValidator::Diagnostic& diagnostic);

    Text CName(const Text& name);
    Text TypeName(const TypeInfo& type);
    void AppendGlobalField(Text& output, const AssemblyProgram::Field& field);

} // namespace VoidScriptLoweringDetail

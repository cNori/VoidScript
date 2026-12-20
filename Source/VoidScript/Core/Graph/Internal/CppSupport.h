#pragma once
#include "../CppGenerator.h"
#include "../Lookup.h"
#include "../../ASM/AssemblyIndex.h"
#include "../../ASM/ControlFlow.h"
#include "../../ASM/MemoryLayout.h"
#include "../../Runtime/CompositeInitializer.h"
#include "../../ASM/Register.h"
#include <stdio.h>
#include <string.h>

namespace VoidScriptCppDetail
{

    using Text = AssemblyProgram::Text;
    using I = AssemblyInstruction;
    using P = I::Paramiter;
    using K = TypeInfo::Kind;
    constexpr size_t None = static_cast<size_t>(-1);
    Text Number(size_t n);
    // Preserve source identifiers. Encode punctuation for qualified names; native
    // identifier collisions intentionally remain visible to the C++ compiler.
    Text operator+(const Text& a, const Text& b);
    Text operator+(const Text& a, const char* b);
    Text operator+(const char* a, const Text& b);
    Text Name(const Text& source);
    bool Exec(const TypeInfo& t);

    // VASM reads bool values as 0/1 i32. Native bool references use call-site bridges.
    K Normalize(K t);
    uint32_t Mask(K t);
    K Single(uint32_t mask);
    const char* ScalarName(K t);
    bool Floating(K t);
    const char* Unsigned(K t);
    Text Cast(const char* type, const Text& value);
    Text Binary(const Text& a, const char* op, const Text& b);
    Text NativeName(const IContainer* container);

} // namespace VoidScriptCppDetail

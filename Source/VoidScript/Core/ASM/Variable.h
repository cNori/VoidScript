#pragma once
#include "../VEUtils.h"
#include "../TypeInfo.h"

// Opaque until assembly variable parsing is implemented.
struct AssemblyVariable
{
    VEUtils::String Text;
    TypeInfo DeclaredType;
};

#pragma once
#include "VE_TypeInfo.h"
#include "VE_Struct.h"
#include "VE_Graph.h"
#include "VE_Wildcard.h"

// Type metadata plus a representation stored by value. Data selects inline,
// shared, erased or other storage; this wrapper adds no pointer indirection.
// Descriptor views borrow their module/registry-owned storage.
template <typename Data> struct VE_RuntimeObject
{
    VE_TypeInfo __TypeInfo{};
    Data __Data{};
};

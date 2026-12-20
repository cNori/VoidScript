#pragma once

// Nullable data slot. RuntimeObject supplies the held value's type metadata.
// This representation alone does not determine payload ownership.
template <typename Data> struct VE_Wildcard
{
    Data** __this = nullptr;
};

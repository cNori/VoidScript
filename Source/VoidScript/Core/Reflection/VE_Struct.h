#pragma once

// Inline value representation. VoidScript Make/Copy/Destroy are compiler-generated
// from the fields. This layout alone does not insert those generated calls.
template <typename Data> struct VE_Struct
{
    Data __this{};
};

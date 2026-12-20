#pragma once
#include <stdint.h>
#include "VE_VTable.h"

// Shared graph representation. The stable pointer slot and its shared block
// have externally managed lifetimes; this layout defines no retain/release API.
// Construction must set RefCount to 1 before user Make. Graph Copy chooses a
// shared or independent result; a shared result retains without payload copying.
// The final owning release (1 -> 0) calls user Destroy exactly once.
struct VE_GraphHeader
{
    uint64_t RefCount = 0;
    VE_EventTable __Events;
};

template <typename Data> struct VE_Graph
{
    // Uses the outer Data parameter; no shadowing nested template is necessary.
    struct Sharded : VE_GraphHeader
    {
        Data __this;
        template <class... Args> explicit Sharded(Args&&... args) : __this(static_cast<Args&&>(args)...) {}
    };
    Sharded** __Sharded = nullptr;
};

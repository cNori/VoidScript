#pragma once
#include "SharedGraph.h"
namespace VoidScriptRuntime
{
    template <class...> using GraphVoid = void;
    // Native objects can be destroyed by their host. Keep their allocation separate
    // from the stable graph header, and observe host deletion to invalidate handles.
    template <class T, class = void> struct GraphPayloadStorage
    {
        template <class... Args> static void Make(SharedGraphControl* c, Args&&... args)
        {
            using Shared = typename VE_Graph<T>::Sharded;
            void* memory = FormatAllocate(sizeof(Shared), alignof(Shared));
            if (!memory)
                abort();
            Shared* block = nullptr;
            try
            {
                block = new (memory) Shared(static_cast<Args&&>(args)...);
            }
            catch (...)
            {
                FormatFree(memory);
                throw;
            }
            if (!block->__Events.Initialize(c->Type.VTable))
            {
                block->~Sharded();
                FormatFree(block);
                abort();
            }
            block->RefCount = 1;
            c->Block = block;
            c->Payload = &block->__this;
        }
        static void Finalize(SharedGraphControl* c)
        {
            auto* block = static_cast<typename VE_Graph<T>::Sharded*>(c->Block);
            c->Block = nullptr;
            c->Payload = nullptr;
            block->~Sharded();
            FormatFree(block);
        }
    };
    template <class T> struct GraphPayloadStorage<T, GraphVoid<typename T::template __ve_native_lifetime<T>>>
    {
        using Policy = typename T::template __ve_native_lifetime<T>;
        static void Deleted(void* context)
        {
            auto* c = static_cast<SharedGraphControl*>(context);
            c->Context = nullptr;
            c->Payload = nullptr;
            auto* header = SharedGraphControl::Header(c);
            c->Block = nullptr;
            if (header)
            {
                header->~VE_GraphHeader();
                FormatFree(header);
            }
        }
        template <class... Args> static void Make(SharedGraphControl* c, Args&&... args)
        {
            auto* memory = FormatAllocate(sizeof(VE_GraphHeader), alignof(VE_GraphHeader));
            if (!memory)
                abort();
            auto* header = new (memory) VE_GraphHeader();
            if (!header->__Events.Initialize(c->Type.VTable))
            {
                header->~VE_GraphHeader();
                FormatFree(header);
                abort();
            }
            T* payload = nullptr;
            try
            {
                payload = Policy::Construct(static_cast<Args&&>(args)...);
            }
            catch (...)
            {
                header->~VE_GraphHeader();
                FormatFree(header);
                throw;
            }
            if (!payload)
            {
                header->~VE_GraphHeader();
                FormatFree(header);
                abort();
            }
            header->RefCount = 1;
            c->Block = header;
            c->Payload = payload;
            c->Context = Policy::Observe(payload, c, &Deleted);
        }
        static void Finalize(SharedGraphControl* c)
        {
            auto* payload = static_cast<T*>(c->Payload);
            auto* header = SharedGraphControl::Header(c);
            if (c->Context)
                Policy::Unobserve(c->Context);
            c->Context = nullptr;
            c->Block = nullptr;
            c->Payload = nullptr;
            if (payload)
                Policy::Destroy(payload);
            if (header)
            {
                header->~VE_GraphHeader();
                FormatFree(header);
            }
        }
    };
} // namespace VoidScriptRuntime
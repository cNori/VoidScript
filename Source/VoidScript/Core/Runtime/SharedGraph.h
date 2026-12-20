#pragma once
#include "../Reflection/VE_RuntimeObject.h"
#include "FormatArray.h"
#include <stdlib.h>
#include <string.h>

namespace VoidScriptRuntime
{
    // One stable slot for both native and interpreted graph objects. The object ABI
    // is VE_RuntimeObject<VE_Graph<T>>; the control is a module-owned sidecar, never
    // part of a source payload. RefCount lives in the shared block, not in this sidecar.
    struct SharedGraphControl
    {
        void* Block = nullptr;
        void* Payload = nullptr;
        void* Context = nullptr;
        void* Owner = nullptr;
        VE_TypeInfo Type{};
        void (*Release)(SharedGraphControl*) = nullptr;
        void (*Finalize)(SharedGraphControl*) = nullptr;
        SharedGraphControl* Next = nullptr;
        size_t Pins = 1;
        bool Closing = false;
        size_t Releasing = 0;
        void (*DeleteControl)(SharedGraphControl*) = nullptr;
        using Object = VE_RuntimeObject<VE_Graph<unsigned char>>;
        static SharedGraphControl* FromSlot(void** slot)
        {
            return slot ? reinterpret_cast<SharedGraphControl*>(reinterpret_cast<unsigned char*>(slot) -
                                                                offsetof(SharedGraphControl, Block))
                        : nullptr;
        }
        static Object View(SharedGraphControl* control)
        {
            Object object{};
            if (control)
            {
                object.__TypeInfo = control->Type;
                object.__Data.__Sharded = reinterpret_cast<VE_Graph<unsigned char>::Sharded**>(&control->Block);
            }
            return object;
        }
        static void** Slot(const Object& object)
        {
            return reinterpret_cast<void**>(object.__Data.__Sharded);
        }
        static VE_GraphHeader* Header(SharedGraphControl* control)
        {
            return control ? static_cast<VE_GraphHeader*>(control->Block) : nullptr;
        }
        static uint64_t Count(SharedGraphControl* control)
        {
            auto* header = Header(control);
            return header ? header->RefCount : 0;
        }
        static bool Valid(SharedGraphControl* control)
        {
            return Count(control) != 0;
        }
        static bool Retain(SharedGraphControl* control)
        {
            auto* header = Header(control);
            if (!header || !header->RefCount || header->RefCount == UINT64_MAX)
                return false;
            ++header->RefCount;
            return true;
        }
        static bool BeginDestroy(SharedGraphControl* control)
        {
            auto* header = Header(control);
            if (!header)
                return false;
            if (!header->RefCount)
                return false;
            return --header->RefCount == 0;
        }
        static void FinishDestroy(SharedGraphControl* control)
        {
            if (!control || !control->Block)
                return;
            if (control->Finalize)
                control->Finalize(control);
            else
            {
                auto* header = Header(control);
                header->~VE_GraphHeader();
                FormatFree(control->Block);
                control->Block = nullptr;
                control->Payload = nullptr;
            }
        }
        static bool ReleaseOne(SharedGraphControl* control)
        {
            if (!Valid(control))
                return false;
            struct Guard
            {
                SharedGraphControl* C;
                Guard(SharedGraphControl* c) : C(c)
                {
                    ++C->Releasing;
                }
                ~Guard()
                {
                    --C->Releasing;
                }
            } guard(control);
            if (control->Release)
                control->Release(control);
            else if (BeginDestroy(control))
                FinishDestroy(control);
            return true;
        }
        static bool DestroyAll(SharedGraphControl* control)
        {
            if (!Valid(control))
                return false;
            Header(control)->RefCount = 1;
            return ReleaseOne(control);
        }
        static void Hold(SharedGraphControl* control)
        {
            if (control)
            {
                if (control->Pins == SIZE_MAX)
                    abort();
                ++control->Pins;
            }
        }
        static void Drop(SharedGraphControl* control)
        {
            if (control && !--control->Pins)
            {
                if (control->DeleteControl)
                    control->DeleteControl(control);
                else
                    delete control;
            }
        }
        static size_t PayloadOffset(size_t alignment)
        {
            return sizeof(VE_GraphHeader) + (alignment - sizeof(VE_GraphHeader) % alignment) % alignment;
        }
        bool Allocate(size_t size, size_t alignment)
        {
            if (Block || !size || !alignment || (alignment & (alignment - 1)))
                return false;
            const auto offset = PayloadOffset(alignment);
            if (size > SIZE_MAX - offset)
                return false;
            Block = FormatAllocate(offset + size,
                                   alignment > alignof(VE_GraphHeader) ? alignment : alignof(VE_GraphHeader));
            if (!Block)
                return false;
            auto* header = new (Block) VE_GraphHeader();
            Payload = static_cast<unsigned char*>(Block) + offset;
            if (!header->__Events.Initialize(Type.VTable))
            {
                header->~VE_GraphHeader();
                FormatFree(Block);
                Block = nullptr;
                Payload = nullptr;
                return false;
            }
            header->RefCount = 1;
            return true;
        }
    };
} // namespace VoidScriptRuntime

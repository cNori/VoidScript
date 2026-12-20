#pragma once
#include "SharedGraph.h"
namespace VoidScriptRuntime
{
    class GraphLifetime
    {
    public:
        struct Handle
        {
            uintptr_t Identity = 0;
        };
        using Destructor = void (*)(void*);
        using Object = SharedGraphControl::Object;
        // This is the exact generated graph wrapper ABI: metadata followed by one
        // nullable shared-slot pointer. Methods add no fields to its representation.
        class Reference
        {
        public:
            Object __Object{};
            Reference() = default;
            Reference(const Reference& other) : __Object(other.__Object)
            {
                if (auto* c = Control())
                {
                    SharedGraphControl::Hold(c);
                    if (!SharedGraphControl::Retain(c))
                    {
                        SharedGraphControl::Drop(c);
                        __Object.__Data.__Sharded = nullptr;
                    }
                }
            }
            Reference(Reference&& other) noexcept : __Object(other.__Object)
            {
                other.__Object.__Data.__Sharded = nullptr;
            }
            ~Reference()
            {
                Reset();
            }
            Reference& operator=(const Reference& other)
            {
                if (this != &other)
                {
                    Reference next(other);
                    *this = static_cast<Reference&&>(next);
                }
                return *this;
            }
            Reference& operator=(Reference&& other) noexcept
            {
                if (this != &other)
                {
                    Reset();
                    __Object = other.__Object;
                    other.__Object.__Data.__Sharded = nullptr;
                }
                return *this;
            }
            SharedGraphControl* Control() const
            {
                return SharedGraphControl::FromSlot(SharedGraphControl::Slot(__Object));
            }
            void Reset()
            {
                auto* c = Control();
                __Object.__Data.__Sharded = nullptr;
                if (c)
                {
                    SharedGraphControl::ReleaseOne(c);
                    SharedGraphControl::Drop(c);
                }
            }
            bool Destroy()
            {
                return SharedGraphControl::DestroyAll(Control());
            }
            bool IsValid() const
            {
                return SharedGraphControl::Valid(Control());
            }
            uint64_t RefCount() const
            {
                return SharedGraphControl::Count(Control());
            }
            void** DataRef() const
            {
                auto* c = Control();
                return c ? &c->Payload : nullptr;
            }
            void* Payload() const
            {
                auto* c = Control();
                return IsValid() ? c->Payload : nullptr;
            }
            void* Context() const
            {
                auto* c = Control();
                return c ? c->Context : nullptr;
            }
            uintptr_t Identity() const
            {
                return reinterpret_cast<uintptr_t>(SharedGraphControl::Slot(__Object));
            }
            void SetType(const VE_TypeInfo& type)
            {
                __Object.__TypeInfo = type;
            }
            static Reference BorrowedView(const Object& object)
            {
                Reference value;
                auto* c = SharedGraphControl::FromSlot(SharedGraphControl::Slot(object));
                if (c && SharedGraphControl::Retain(c))
                {
                    SharedGraphControl::Hold(c);
                    value.__Object = object;
                }
                return value;
            }
            void Adopt(Handle handle)
            {
                Reset();
                auto* c = SharedGraphControl::FromSlot(reinterpret_cast<void**>(handle.Identity));
                if (c)
                {
                    SharedGraphControl::Hold(c);
                    __Object = SharedGraphControl::View(c);
                }
            }
        };

    private:
        struct Entry
        {
            SharedGraphControl* Control = nullptr;
            Destructor Destroy = nullptr;
            Entry* Next = nullptr;
        };
        Entry* _entries = nullptr;
        bool _closing = false;
        SharedGraphControl* Find(Handle handle) const
        {
            if (!handle.Identity)
                return nullptr;
            for (auto* e = _entries; e; e = e->Next)
                if (reinterpret_cast<uintptr_t>(&e->Control->Block) == handle.Identity)
                    return e->Control;
            return nullptr;
        }

    public:
        GraphLifetime() = default;
        GraphLifetime(const GraphLifetime&) = delete;
        GraphLifetime& operator=(const GraphLifetime&) = delete;
        ~GraphLifetime()
        {
            _closing = true;
            while (_entries)
            {
                auto* e = _entries;
                _entries = e->Next;
                SharedGraphControl::DestroyAll(e->Control);
                SharedGraphControl::Drop(e->Control);
                delete e;
            }
        }
        Handle CreateLayout(void* context, const VE_TypeInfo& type, Destructor destroy)
        {
            if (_closing)
                return {};
            auto* control = new SharedGraphControl();
            control->Context = context;
            control->Type = type;
            if (!control->Allocate(type.PayloadSize, type.PayloadAlignment))
            {
                delete control;
                return {};
            }
            auto* entry = new Entry{control, destroy, _entries};
            _entries = entry;
            control->Release = [](SharedGraphControl* c)
            {
                if (SharedGraphControl::BeginDestroy(c))
                    SharedGraphControl::FinishDestroy(c);
            };
            control->Owner = entry;
            control->Finalize = [](SharedGraphControl* c)
            {
                auto* e = static_cast<Entry*>(c->Owner);
                void* block = c->Block;
                if (e->Destroy)
                    e->Destroy(c->Context);
                c->Block = nullptr;
                c->Payload = nullptr;
                static_cast<VE_GraphHeader*>(block)->~VE_GraphHeader();
                FormatFree(block);
            };
            return {reinterpret_cast<uintptr_t>(&control->Block)};
        }
        Handle Create(void* payload, Destructor destroy = nullptr)
        {
            if (_closing || !payload)
                return {};
            VE_TypeInfo type;
            type.PayloadSize = 1;
            type.PayloadAlignment = 1;
            auto* c = new SharedGraphControl();
            c->Type = type;
            if (!c->Allocate(1, 1))
            {
                delete c;
                return {};
            }
            c->Payload = payload;
            c->Context = payload;
            auto* e = new Entry{c, destroy, _entries};
            _entries = e;
            c->Release = [](SharedGraphControl* item)
            {
                if (SharedGraphControl::BeginDestroy(item))
                    SharedGraphControl::FinishDestroy(item);
            };
            c->Finalize = [](SharedGraphControl* item)
            {
                auto* entry = static_cast<Entry*>(item->Owner);
                void* block = item->Block;
                item->Block = nullptr;
                item->Payload = nullptr;
                if (entry->Destroy)
                    entry->Destroy(item->Context);
                static_cast<VE_GraphHeader*>(block)->~VE_GraphHeader();
                FormatFree(block);
            };
            c->Owner = e;
            return {reinterpret_cast<uintptr_t>(&c->Block)};
        }
        template <typename T> Handle CreateOwned(T* payload)
        {
            return Create(payload, [](void* data) { delete static_cast<T*>(data); });
        }
        bool Retain(Handle handle)
        {
            return SharedGraphControl::Retain(Find(handle));
        }
        bool Acquire(Handle handle, Reference& output)
        {
            auto* c = Find(handle);
            if (!c || !SharedGraphControl::Retain(c))
                return false;
            Reference next;
            SharedGraphControl::Hold(c);
            next.__Object = SharedGraphControl::View(c);
            output = static_cast<Reference&&>(next);
            return true;
        }
        bool Destroy(Handle handle)
        {
            return SharedGraphControl::DestroyAll(Find(handle));
        }
        bool Release(Handle handle)
        {
            return SharedGraphControl::ReleaseOne(Find(handle));
        }
        uint64_t RefCount(Handle handle) const
        {
            return SharedGraphControl::Count(Find(handle));
        }
        bool IsValid(Handle handle) const
        {
            return RefCount(handle) > 0;
        }
        bool IsDestroyed(Handle handle) const
        {
            return handle.Identity && !IsValid(handle);
        }
        void* Payload(Handle handle) const
        {
            auto* c = Find(handle);
            return SharedGraphControl::Valid(c) ? c->Context : nullptr;
        }
        void* Data(Handle handle) const
        {
            auto* c = Find(handle);
            return SharedGraphControl::Valid(c) ? c->Payload : nullptr;
        }
        SharedGraphControl* Control(Handle handle) const
        {
            return Find(handle);
        }
        static bool Query(void* context, uintptr_t identity, uint64_t& count)
        {
            if (!context)
                return false;
            auto n = static_cast<GraphLifetime*>(context)->RefCount({identity});
            count = n;
            return true;
        }
    };
    static_assert(sizeof(GraphLifetime::Reference) == sizeof(SharedGraphControl::Object),
                  "Graph object ABI must match C++.");
} // namespace VoidScriptRuntime

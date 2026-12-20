#pragma once
#include "GraphPayloadStorage.h"
namespace VoidScriptRuntime
{
    class GraphObjectStorage
    {
        SharedGraphControl* _entries = nullptr;
        bool _closing = false;
        template <class T> static SharedGraphControl* Control(VE_RuntimeObject<VE_Graph<T>> object)
        {
            return SharedGraphControl::FromSlot(reinterpret_cast<void**>(object.__Data.__Sharded));
        }
        template <class T> static VE_RuntimeObject<VE_Graph<T>> View(SharedGraphControl* c)
        {
            VE_RuntimeObject<VE_Graph<T>> value{};
            value.__TypeInfo = c->Type;
            value.__Data.__Sharded = reinterpret_cast<typename VE_Graph<T>::Sharded**>(&c->Block);
            return value;
        }

    public:
        ~GraphObjectStorage()
        {
            Close();
            while (_entries)
            {
                auto* c = _entries;
                _entries = c->Next;
                SharedGraphControl::Drop(c);
            }
        }
        void Close()
        {
            if (_closing)
                return;
            _closing = true;
            SharedGraphControl* reverse = nullptr;
            while (_entries)
            {
                auto* n = _entries->Next;
                _entries->Next = reverse;
                reverse = _entries;
                _entries = n;
            }
            _entries = reverse;
            for (auto* c = _entries; c; c = c->Next)
                SharedGraphControl::DestroyAll(c);
        }
        template <class T>
        void Prepare(VE_RuntimeObject<VE_Graph<T>>& object,
                     const VE_TypeInfo& type,
                     void (*destroy)(VE_RuntimeObject<VE_Graph<T>>))
        {
            if (_closing)
                abort();
            if (auto* old = Control(object))
            {
                SharedGraphControl::ReleaseOne(old);
                SharedGraphControl::Drop(old);
            }
            struct NativeControl : SharedGraphControl
            {
                void (*Destroy)(VE_RuntimeObject<VE_Graph<T>>) = nullptr;
            };
            auto* c = new NativeControl();
            SharedGraphControl::Hold(c);
            c->Type = type;
            c->Destroy = destroy;
            c->DeleteControl = [](SharedGraphControl* base) { delete static_cast<NativeControl*>(base); };
            c->Release = [](SharedGraphControl* base)
            {
                auto* c = static_cast<NativeControl*>(base);
                if (c->Destroy)
                    c->Destroy(View<T>(c));
                else if (SharedGraphControl::BeginDestroy(c))
                    SharedGraphControl::FinishDestroy(c);
            };
            c->Finalize = [](SharedGraphControl* base) { GraphPayloadStorage<T>::Finalize(base); };
            c->Next = _entries;
            _entries = c;
            object = View<T>(c);
        }
        template <class T, class... Args> static void Make(VE_RuntimeObject<VE_Graph<T>> object, Args&&... args)
        {
            auto* c = Control(object);
            if (!c || c->Block)
                abort();
            GraphPayloadStorage<T>::Make(c, static_cast<Args&&>(args)...);
        }
        template <class T> VE_RuntimeObject<VE_Graph<T>> Find(T* payload, const VE_TypeInfo& type)
        {
            for (auto* c = _entries; c; c = c->Next)
                if (c->Payload == payload && c->Type.Id == type.Id)
                    return View<T>(c);
            abort();
        }
        template <class T> static T* Get(VE_RuntimeObject<VE_Graph<T>> object)
        {
            auto* c = Control(object);
            if (!c || !c->Block)
                abort();
            return static_cast<T*>(c->Payload);
        }
        template <class T> static VE_EventTable& Events(VE_RuntimeObject<VE_Graph<T>> object)
        {
            auto* c = Control(object);
            if (!SharedGraphControl::Valid(c))
                abort();
            return SharedGraphControl::Header(c)->__Events;
        }
        template <class T> static bool Valid(VE_RuntimeObject<VE_Graph<T>> object)
        {
            return SharedGraphControl::Valid(Control(object));
        }
        template <class T> static uint64_t Count(VE_RuntimeObject<VE_Graph<T>> object)
        {
            return SharedGraphControl::Count(Control(object));
        }
        template <class T> static VE_RuntimeObject<VE_Graph<T>> Retain(VE_RuntimeObject<VE_Graph<T>> object)
        {
            if (!SharedGraphControl::Retain(Control(object)))
                abort();
            SharedGraphControl::Hold(Control(object));
            return object;
        }
        template <class T> static void ReleaseOwner(VE_RuntimeObject<VE_Graph<T>> object)
        {
            auto* c = Control(object);
            if (c && !c->Releasing)
                SharedGraphControl::Drop(c);
        }
        template <class T> static bool BeginDestroy(VE_RuntimeObject<VE_Graph<T>> object)
        {
            return SharedGraphControl::BeginDestroy(Control(object));
        }
        template <class T> void FinishDestroy(VE_RuntimeObject<VE_Graph<T>> object)
        {
            SharedGraphControl::FinishDestroy(Control(object));
        }
    };
} // namespace VoidScriptRuntime

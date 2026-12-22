#pragma once
#include "Engine/Core/Memory/Memory.h"
#include "Engine/Scripting/ScriptingObject.h"
#include "VE_Reflect.h"
#include "Engine/Platform/Base/WindowBase.h"
namespace VoidScriptHost
{
    template <class T, bool IsObject = __is_base_of(Object, T), bool IsScript = __is_base_of(ScriptingObject, T)>
    struct NativeLifetime
    {
        template <class... Args> static T* Construct(Args&&... args)
        {
            void* storage = Allocator::Allocate(sizeof(T), alignof(T));
            if (!storage)
                return nullptr;
            try
            {
                return ConstructAt(storage, static_cast<Args&&>(args)...);
            }
            catch (...)
            {
                Allocator::Free(storage);
                throw;
            }
        }
        template <class... Args> static T* ConstructAt(void* storage, Args&&... args)
        {
            return ::new (storage) T(static_cast<Args&&>(args)...);
        }
        static void DestroyAt(T* object)
        {
            object->~T();
        }
        static void Destroy(T* object)
        {
            if (object)
            {
                DestroyAt(object);
                Allocator::Free(object);
            }
        }
        static void* Observe(T*, void*, VE_Reflect::DeletedFn)
        {
            return nullptr;
        }
        static void Unobserve(void*) {}
    };
    // Window close releases GPU backbuffers before the Object deletion protocol.
    template <class T, bool IsWindow = __is_base_of(WindowBase, T)> struct NativeObjectCleanup
    {
        static void Run(T*) {}
    };
    template <class T> struct NativeObjectCleanup<T, true>
    {
        static void Run(T* object)
        {
            object->Close(ClosingReason::EngineExit);
        }
    };
    template <class T> struct NativeLifetime<T, true, false> : NativeLifetime<T, false, false>
    {
        static void Destroy(T* object)
        {
            if (object)
            {
                NativeObjectCleanup<T>::Run(object);
                object->DeleteObjectNow();
            }
        }
    };
    template <class T> struct NativeLifetime<T, true, true> : NativeLifetime<T, true, false>
    {
        struct Watch
        {
            ScriptingObject* Object;
            void* Context;
            VE_Reflect::DeletedFn Callback;
            void Deleted(ScriptingObject*)
            {
                Object = nullptr;
                auto callback = Callback;
                void* context = Context;
                callback(context);
                delete this;
            }
        };
        static void* Observe(T* object, void* context, VE_Reflect::DeletedFn deleted)
        {
            auto* watch = new Watch{object, context, deleted};
            object->Deleted.template Bind<Watch, &Watch::Deleted>(watch);
            return watch;
        }
        static void Unobserve(void* token)
        {
            auto* watch = static_cast<Watch*>(token);
            if (!watch)
                return;
            if (watch->Object)
                watch->Object->Deleted.template Unbind<Watch, &Watch::Deleted>(watch);
            delete watch;
        }
    };
} // namespace VoidScriptHost

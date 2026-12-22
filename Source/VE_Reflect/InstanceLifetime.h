#pragma once
#include <new>

namespace VE_Reflect
{
    namespace Detail
    {
        template <class T, class Policy, class... Args>
        auto ConstructAt(int, void* storage, Args&&... args)
            -> decltype(Policy::ConstructAt(storage, static_cast<Args&&>(args)...), void())
        {
            Policy::ConstructAt(storage, static_cast<Args&&>(args)...);
        }

        template <class T, class Policy, class... Args>
        void ConstructAt(long, void* storage, Args&&... args)
        {
            ::new (storage) T(static_cast<Args&&>(args)...);
        }

        template <class T, class Policy>
        auto DestroyAt(int, T* object) -> decltype(Policy::DestroyAt(object), void())
        {
            Policy::DestroyAt(object);
        }

        template <class T, class Policy>
        void DestroyAt(long, T* object)
        {
            object->~T();
        }
    }

    // Placement storage belongs to the caller. A heap factory or deleter
    // must never be used on this path.
    template <class T, class Policy, class... Args>
    void ConstructAt(void* storage, Args&&... args)
    {
        Detail::ConstructAt<T, Policy>(0, storage, static_cast<Args&&>(args)...);
    }

    template <class T, class Policy>
    void DestroyAt(T* object)
    {
        Detail::DestroyAt<T, Policy>(0, object);
    }
}

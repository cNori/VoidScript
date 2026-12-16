#pragma once
#include "Engine/Core/Memory/Memory.h"
#include "Engine/Scripting/ScriptingObject.h"
#include "VE_Reflect.h"
namespace VoidScriptHost
{
template<class T,bool IsObject=__is_base_of(Object,T),bool IsScript=__is_base_of(ScriptingObject,T)>
struct NativeLifetime
{
    template<class... Args> static T* Construct(Args&&... args)
    {
        void* storage=Allocator::Allocate(sizeof(T),alignof(T));if(!storage)return nullptr;
        try{return ::new(storage) T(static_cast<Args&&>(args)...);}catch(...){Allocator::Free(storage);throw;}
    }
    static void Destroy(T* object){if(object){object->~T();Allocator::Free(object);}}
    static void* Observe(T*,void*,VE_Reflect::DeletedFn){return nullptr;}
    static void Unobserve(void*){}
};
template<class T> struct NativeLifetime<T,true,false> : NativeLifetime<T,false,false>
{static void Destroy(T* object){if(object)object->DeleteObjectNow();}};
template<class T> struct NativeLifetime<T,true,true> : NativeLifetime<T,true,false>
{
    struct Watch
    {
        ScriptingObject* Object;void* Context;VE_Reflect::DeletedFn Callback;
        void Deleted(ScriptingObject*){Object=nullptr;auto callback=Callback;void* context=Context;callback(context);delete this;}
    };
    static void* Observe(T* object,void* context,VE_Reflect::DeletedFn deleted)
    {auto* watch=new Watch{object,context,deleted};object->Deleted.template Bind<Watch,&Watch::Deleted>(watch);return watch;}
    static void Unobserve(void* token)
    {auto* watch=static_cast<Watch*>(token);if(!watch)return;if(watch->Object)watch->Object->Deleted.template Unbind<Watch,&Watch::Deleted>(watch);delete watch;}
};
}

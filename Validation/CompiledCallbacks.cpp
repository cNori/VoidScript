#include "Core/Runtime/CompiledCallbacks.h"
#include <assert.h>
#include <stdio.h>
using namespace VoidScriptRuntime;
static int created = 0, destroyed = 0, unobserved = 0;
struct Watch
{
    void* Context;
    void (*Deleted)(void*);
};
template <class T> struct HostPolicy;
struct Payload
{
    template <class T> using __ve_native_lifetime = HostPolicy<T>;
    int Value;
    Watch* Observer = nullptr;
    explicit Payload(int value) : Value(value)
    {
        ++created;
    }
    ~Payload()
    {
        ++destroyed;
    }
};
template <class T> struct HostPolicy
{
    template <class... A> static T* Construct(A&&... args)
    {
        return new T(static_cast<A&&>(args)...);
    }
    static void Destroy(T* value)
    {
        delete value;
    }
    static void* Observe(T* value, void* context, void (*deleted)(void*))
    {
        return value->Observer = new Watch{context, deleted};
    }
    static void Unobserve(void* token)
    {
        ++unobserved;
        delete static_cast<Watch*>(token);
    }
};
int main()
{
    GraphObjectStorage objects;
    CompiledCallbacks callbacks;
    VE_TypeInfo type{};
    VE_RuntimeObject<VE_Graph<Payload>> first{};
    objects.Prepare<Payload>(first, type, nullptr);
    objects.Make(first, 42);
    int calls = 0;
    VE_Reflect::Callback callback(callbacks.Add(first,
                                                [&](void* const*, size_t)
                                                {
                                                    ++calls;
                                                    return true;
                                                }));
    assert(callback.Invoke(nullptr, 0) && calls == 1);
    assert(objects.Get(first)->Value == 42);
    // External host deletion invalidates the slot and callbacks without a second delete.
    auto* payload = objects.Get(first);
    auto* watch = payload->Observer;
    delete payload;
    watch->Deleted(watch->Context);
    delete watch;
    assert(!objects.Valid(first) && !callback.Invoke(nullptr, 0) && calls == 1);
    GraphObjectStorage::ReleaseOwner(first);
    VE_RuntimeObject<VE_Graph<Payload>> second{};
    objects.Prepare<Payload>(second, type, nullptr);
    objects.Make(second, 7);
    VE_Reflect::Callback retained(callbacks.Add(second,
                                                [&](void* const*, size_t)
                                                {
                                                    ++calls;
                                                    return true;
                                                }));
    assert(retained.Invoke(nullptr, 0));
    callbacks.Close();
    assert(!retained.Invoke(nullptr, 0));
    objects.Close();
    assert(created == 2 && destroyed == 2 && unobserved == 1);
    GraphObjectStorage::ReleaseOwner(second);
    puts("COMPILED_CALLBACK_LIFETIME_PASS");
}
#pragma once
#include "GraphObjectStorage.h"
#include "../../../VE_Reflect/Callback.h"
namespace VoidScriptRuntime
{
    // Module-owned callback contexts. Native delegates keep only a revocable control;
    // revocation happens before generated code or captured receiver metadata unloads.
    class CompiledCallbacks
    {
        struct Entry
        {
            Entry* Next = nullptr;
            void* Handle = nullptr;
            SharedGraphControl* Receiver = nullptr;
            virtual ~Entry()
            {
                SharedGraphControl::Drop(Receiver);
            }
        };
        template <class F> struct Target : Entry
        {
            F Function;
            explicit Target(F function) : Function(static_cast<F&&>(function)) {}
            static bool Invoke(void* context, void* const* args, size_t count)
            {
                auto& target = *static_cast<Target*>(context);
                if (target.Receiver && !SharedGraphControl::Valid(target.Receiver))
                    return false;
                try
                {
                    return target.Function(args, count);
                }
                catch (...)
                {
                    return false;
                }
            }
        };
        Entry* _head = nullptr;
        bool _closed = false;
        template <class F> void* AddTarget(SharedGraphControl* receiver, F function)
        {
            if (_closed)
                abort();
            auto* target = new Target<F>(static_cast<F&&>(function));
            target->Receiver = receiver;
            SharedGraphControl::Hold(receiver);
            target->Handle = VE_Reflect::Callback::Create(&Target<F>::Invoke, target);
            target->Next = _head;
            _head = target;
            return target->Handle;
        }

    public:
        CompiledCallbacks() = default;
        CompiledCallbacks(const CompiledCallbacks&) = delete;
        CompiledCallbacks& operator=(const CompiledCallbacks&) = delete;
        ~CompiledCallbacks()
        {
            Close();
        }
        template <class F> void* Add(F function)
        {
            return AddTarget(nullptr, static_cast<F&&>(function));
        }
        template <class T, class F> void* Add(VE_RuntimeObject<VE_Graph<T>> receiver, F function)
        {
            return AddTarget(SharedGraphControl::FromSlot(reinterpret_cast<void**>(receiver.__Data.__Sharded)),
                             static_cast<F&&>(function));
        }
        void Close()
        {
            if (_closed)
                return;
            _closed = true;
            while (_head)
            {
                auto* target = _head;
                _head = target->Next;
                VE_Reflect::Callback::Revoke(target->Handle);
                delete target;
            }
        }
    };
} // namespace VoidScriptRuntime
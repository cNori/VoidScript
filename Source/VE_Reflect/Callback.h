#pragma once
#include <stddef.h>
#include <stdlib.h>
#include <new>

namespace VE_Reflect
{
    // Generated native delegates retain this revocable target. Unloading an interpreted
    // module revokes the target before its methods or receiver storage are destroyed.
    class Callback
    {
    public:
        using InvokeFn = bool (*)(void*, void* const*, size_t);
        struct Control
        {
            size_t References = 1;
            InvokeFn Invoke = nullptr;
            void* Context = nullptr;
        };

    private:
        Control* _control = nullptr;
        static void Drop(Control* value)
        {
            if (value && !--value->References)
                delete value;
        }

    public:
        Callback() = default;
        explicit Callback(void* value) : _control(static_cast<Control*>(value))
        {
            if (_control)
                ++_control->References;
        }
        Callback(const Callback& other) : Callback(other._control) {}
        Callback& operator=(const Callback& other)
        {
            if (this != &other)
            {
                auto* next = other._control;
                if (next)
                    ++next->References;
                Drop(_control);
                _control = next;
            }
            return *this;
        }
        ~Callback()
        {
            Drop(_control);
        }
        static void* Create(InvokeFn invoke, void* context)
        {
            return new Control{1, invoke, context};
        }
        static void Revoke(void* value)
        {
            auto* c = static_cast<Control*>(value);
            if (c)
            {
                c->Invoke = nullptr;
                c->Context = nullptr;
                Drop(c);
            }
        }
        bool Invoke(void* const* args, size_t count) const
        {
            return _control && _control->Invoke && _control->Invoke(_control->Context, args, count);
        }
    };
} // namespace VE_Reflect

#include "ChipRuntime.h"
#include "AutomationProgram.h"
#include <mutex>
#include <string.h>
namespace VoidScriptRuntime
{
    namespace
    {
        using Program = AutomationProgram;
        struct Pin
        {
            uint64_t Bits = 0;
        };
        struct Instance
        {
            Program Machine;
            Program::Text Error;
            Pin* Pins = nullptr;
            Instance* Next = nullptr;
            ~Instance()
            {
                delete[] Pins;
            }
        };
        struct Registry
        {
            std::mutex Mutex;
            Instance* First = nullptr;
            ~Registry()
            {
                while (First)
                {
                    auto* next = First->Next;
                    delete First;
                    First = next;
                }
            }
            Instance* Find(void* handle)
            {
                for (auto* p = First; p; p = p->Next)
                    if (p == handle)
                        return p;
                return nullptr;
            }
        };
        Registry& Programs()
        {
            static Registry registry;
            return registry;
        }
        thread_local Program::Text CreationError;
        bool Input(Instance* p, uint32_t pin, Scalar type)
        {
            if (!p)
                return false;
            const auto& params = p->Machine.Parameters();
            if (pin >= params.Count() || params[pin].Type != type || params[pin].Output)
            {
                p->Error = Program::Text("Input pin index, scalar type or direction does not match.");
                return false;
            }
            p->Error.Clear();
            return true;
        }
    } // namespace
    void* ChipRuntime::Create(const void* utf8Source, uint64_t count, uint32_t maxProgramBytes)
    {
        CreationError.Clear();
        const Program::Limits limits;
        if (!utf8Source || !count || count > limits.Bytes || !maxProgramBytes)
        {
            CreationError = Program::Text("Invalid chip source size or encoded-program limit.");
            return nullptr;
        }
        Program::Text source;
        source.Append(static_cast<const char*>(utf8Source), size_t(count));
        auto* p = new Instance;
        if (!p->Machine.Assemble(source, p->Error))
        {
            CreationError = p->Error;
            delete p;
            return nullptr;
        }
        Program::Bytes bytes;
        if (!p->Machine.Encode(bytes, p->Error) || bytes.Count() > maxProgramBytes)
        {
            CreationError =
                p->Error.IsEmpty() ? Program::Text("Encoded chip program exceeds its byte limit.") : p->Error;
            delete p;
            return nullptr;
        }
        const auto& params = p->Machine.Parameters();
        p->Pins = new Pin[params.Count()];
        Program::Array<Program::Argument> args;
        for (size_t n = 0; n < params.Count(); ++n)
            args.Add({&p->Pins[n].Bits,
                      sizeof(Pin),
                      params[n].Type,
                      params[n].Output || (params[n].Reference && !params[n].ReadOnly)});
        if (!p->Machine.Begin(args.Data(), args.Count(), p->Error))
        {
            CreationError = p->Error;
            delete p;
            return nullptr;
        }
        auto& registry = Programs();
        std::lock_guard<std::mutex> lock(registry.Mutex);
        p->Next = registry.First;
        registry.First = p;
        return p;
    }
    void ChipRuntime::Destroy(void* program)
    {
        auto& registry = Programs();
        std::lock_guard<std::mutex> lock(registry.Mutex);
        auto** slot = &registry.First;
        while (*slot)
        {
            if (*slot == program)
            {
                auto* p = *slot;
                *slot = p->Next;
                delete p;
                return;
            }
            slot = &(*slot)->Next;
        }
    }
    bool ChipRuntime::SetBool(void* program, uint32_t pin, bool input)
    {
        auto& registry = Programs();
        std::lock_guard<std::mutex> lock(registry.Mutex);
        auto* p = registry.Find(program);
        if (!Input(p, pin, Scalar::Boolean))
            return false;
        p->Pins[pin].Bits = input ? 1 : 0;
        return true;
    }
    bool ChipRuntime::SetFloat(void* program, uint32_t pin, float input)
    {
        auto& registry = Programs();
        std::lock_guard<std::mutex> lock(registry.Mutex);
        auto* p = registry.Find(program);
        if (!Input(p, pin, Scalar::F32))
            return false;
        p->Pins[pin].Bits = 0;
        memcpy(&p->Pins[pin].Bits, &input, sizeof(input));
        return true;
    }
    bool ChipRuntime::GetFloat(void* program, uint32_t pin, float& result)
    {
        auto& registry = Programs();
        std::lock_guard<std::mutex> lock(registry.Mutex);
        auto* p = registry.Find(program);
        if (!p)
            return false;
        const auto& params = p->Machine.Parameters();
        if (pin >= params.Count() || params[pin].Type != Scalar::F32 || !params[pin].Output)
        {
            p->Error = Program::Text("Output pin index, scalar type or direction does not match.");
            return false;
        }
        if (p->Machine.GetState() != Program::State::Yielded && p->Machine.GetState() != Program::State::Completed)
        {
            p->Error = Program::Text("Output is not committed at a yield/return boundary.");
            return false;
        }
        memcpy(&result, &p->Pins[pin].Bits, sizeof(result));
        p->Error.Clear();
        return true;
    }
    ChipExecution ChipRuntime::Step(void* program, uint32_t budget)
    {
        auto& registry = Programs();
        std::lock_guard<std::mutex> lock(registry.Mutex);
        auto* p = registry.Find(program);
        if (!p)
            return ChipExecution::Failed;
        if (p->Machine.GetState() == Program::State::Failed)
            return ChipExecution::Failed;
        Program::Text error;
        const auto state = p->Machine.Step(budget, error);
        if (!error.IsEmpty())
            p->Error = error;
        switch (state)
        {
        case Program::State::Ready:
            return ChipExecution::Ready;
        case Program::State::Yielded:
            return ChipExecution::Yielded;
        case Program::State::BudgetExhausted:
            return ChipExecution::BudgetExhausted;
        case Program::State::Completed:
            return ChipExecution::Completed;
        case Program::State::Failed:
            return ChipExecution::Failed;
        default:
            return ChipExecution::Empty;
        }
    }
    const char* ChipRuntime::LastError(void* program)
    {
        auto& registry = Programs();
        std::lock_guard<std::mutex> lock(registry.Mutex);
        auto* p = registry.Find(program);
        return p ? p->Error.CStr() : CreationError.IsEmpty() ? "Unknown chip handle." : CreationError.CStr();
    }
} // namespace VoidScriptRuntime

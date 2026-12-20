#pragma once
#include "VE_TypeInfo.h"
#include <stdlib.h>
#include <new>

// A vtable describes event contracts. Ordinary nodes/ASM are callable targets,
// never virtual slots. Bindings belong to the graph instance, not the type.
struct VE_VTable
{
    const VE_TypeInfo* Type = nullptr;
    struct Entry
    {
        const VE_TypeInfo* Contract = nullptr;
        const VE_TypeInfo::Node* Event = nullptr;
    };
    static bool SameSignature(const VE_TypeInfo::Node& a, const VE_TypeInfo::Node& b)
    {
        if (a.Parameters.Count != b.Parameters.Count || a.Async != b.Async)
            return false;
        for (size_t n = 0; n < a.Parameters.Count; ++n)
        {
            const auto& x = a.Parameters[n];
            const auto& y = b.Parameters[n];
            if (x.Flow != y.Flow || x.Value.Qualifiers != y.Value.Qualifiers || !x.Value.Type || !y.Value.Type ||
                x.Value.Type->Id != y.Value.Type->Id)
                return false;
        }
        return true;
    }
};

// Backend-neutral function pointer ABI. A VM target can supply a trampoline
// using the same signature; no casts between function/data pointers are used.
class VE_EventTable
{
public:
    using Function = bool (*)(void* context, void* const* arguments, size_t count);
    struct Slot
    {
        VE_VTable::Entry Declaration;
        Function Target = nullptr;
        void* Context = nullptr;
        const VE_TypeInfo* ReceiverType = nullptr;
        bool Native = false;
    };
    static constexpr size_t InvalidSlot = static_cast<size_t>(-1);

private:
    Slot* _slots = nullptr;
    size_t _count = 0, _capacity = 0;
    bool Collect(const VE_TypeInfo* type, const VE_TypeInfo* const* ancestors, size_t depth)
    {
        if (!type)
            return true;
        // Metadata may come from a host; reject cyclic/inordinately deep bases.
        if (depth == 128)
            return false;
        for (size_t n = 0; n < depth; ++n)
            if (ancestors[n] == type)
                return false;
        const VE_TypeInfo* path[128];
        for (size_t n = 0; n < depth; ++n)
            path[n] = ancestors[n];
        path[depth] = type;
        for (const auto& base : type->Extensions)
            if (base.Type &&
                (base.Type->Type == VE_TypeInfo::Kind::Graph || base.Type->Type == VE_TypeInfo::Kind::Interface))
                if (!Collect(base.Type, path, depth + 1))
                    return false;
        for (const auto& event : type->Nodes)
            if (event.Kind == VE_TypeInfo::NodeKind::Event)
            {
                bool present = false;
                for (size_t n = 0; n < _count; ++n)
                    if (_slots[n].Declaration.Contract == type && _slots[n].Declaration.Event == &event)
                    {
                        present = true;
                        break;
                    }
                if (present)
                    continue;
                if (_count == _capacity)
                {
                    const size_t next = _capacity ? _capacity * 2 : 4;
                    if (next < _capacity || next > SIZE_MAX / sizeof(Slot))
                        return false;
                    auto* storage = static_cast<Slot*>(malloc(next * sizeof(Slot)));
                    if (!storage)
                        return false;
                    for (size_t n = 0; n < _count; ++n)
                        new (storage + n) Slot(_slots[n]);
                    for (size_t n = 0; n < _count; ++n)
                        _slots[n].~Slot();
                    free(_slots);
                    _slots = storage;
                    _capacity = next;
                }
                new (_slots + _count) Slot{{type, &event}, nullptr, nullptr, nullptr, false};
                ++_count;
            }
        return true;
    }

public:
    VE_EventTable() = default;
    ~VE_EventTable()
    {
        Clear();
    }
    VE_EventTable(const VE_EventTable&) = delete;
    VE_EventTable& operator=(const VE_EventTable&) = delete;
    void Clear()
    {
        for (size_t n = 0; n < _count; ++n)
            _slots[n].~Slot();
        free(_slots);
        _slots = nullptr;
        _count = _capacity = 0;
    }
    bool Initialize(const VE_VTable* layout)
    {
        Clear();
        if (!layout)
            return true;
        if (Collect(layout->Type, nullptr, 0))
            return true;
        Clear();
        return false;
    }
    size_t Count() const
    {
        return _count;
    }
    const Slot* Get(size_t slot) const
    {
        return slot < _count ? &_slots[slot] : nullptr;
    }
    size_t Find(const VE_TypeInfo& contract, const char* event, size_t overload = 0) const
    {
        for (size_t n = 0; n < _count; ++n)
            if (_slots[n].Declaration.Contract->Id == contract.Id &&
                VE_TypeInfo::Equal(_slots[n].Declaration.Event->Name, event))
            {
                if (!overload--)
                    return n;
            }
        return InvalidSlot;
    }
    bool Bind(size_t slot, const VE_TypeInfo::Node& target)
    {
        if (target.InstanceMethod)
            return false;
        return Bind(slot, target, target.NativeInvoke, nullptr);
    }
    template <class Graph> bool Bind(size_t slot, const VE_TypeInfo::Node& target, const Graph& receiver)
    {
        if (!target.InstanceMethod || !target.NativeReceiverType ||
            target.NativeReceiverType->Id != Graph::GetTypeInfo().Id)
            return false;
        if (!Bind(slot, target, target.NativeInvoke, receiver.__Object.__Data.__Sharded))
            return false;
        _slots[slot].ReceiverType = &Graph::GetTypeInfo();
        _slots[slot].Native = true;
        return true;
    }
    bool Bind(size_t slot, const VE_TypeInfo::Node& signature, Function target, void* context)
    {
        if (slot >= _count || !target || !VE_VTable::SameSignature(*_slots[slot].Declaration.Event, signature))
            return false;
        _slots[slot].Target = target;
        _slots[slot].Context = context;
        _slots[slot].ReceiverType = nullptr;
        _slots[slot].Native = false;
        return true;
    }
    bool Unbind(size_t slot)
    {
        if (slot >= _count)
            return false;
        _slots[slot].Target = nullptr;
        _slots[slot].Context = nullptr;
        return true;
    }
    bool Invoke(size_t slot, void* const* arguments = nullptr, size_t count = 0) const
    {
        if (slot >= _count || !_slots[slot].Target)
            return false;
        const auto binding = _slots[slot];
        size_t expected = 0;
        for (const auto& pin : binding.Declaration.Event->Parameters)
            if (!(pin.Flow == VE_TypeInfo::Direction::In && pin.Value.Type &&
                  pin.Value.Type->Type == VE_TypeInfo::Kind::Exec))
                ++expected;
        if (count != expected || (count && !arguments))
            return false;
        for (size_t n = 0; n < count; ++n)
            if (!arguments[n])
                return false;
        VE_NativeReceiver receiver{binding.ReceiverType, binding.Context};
        return binding.Target(binding.Native ? static_cast<void*>(&receiver) : binding.Context, arguments, count);
    }
};

#include "VE_Reflect.h"
#include <stdlib.h>
#include <string.h>
#include <limits.h>

namespace VE_Reflect
{
    Id Hash(const char* domain, const char* name)
    {
        Id value = UINT64_C(14695981039346656037);
        for (const char* p = domain; p && *p; ++p)
        {
            value ^= static_cast<unsigned char>(*p);
            value *= UINT64_C(1099511628211);
        }
        for (const char* p = name; p && *p; ++p)
        {
            value ^= static_cast<unsigned char>(*p);
            value *= UINT64_C(1099511628211);
        }
        return value ? value : 1;
    }
    const Field* FindField(const Type& type, const char* name)
    {
        if (!name)
            return nullptr;
        for (const auto& field : type.Fields)
            if (!strcmp(field.Name, name))
                return &field;
        return nullptr;
    }
    const EnumValue* FindValue(const Type& type, const char* name)
    {
        if (!name)
            return nullptr;
        for (const auto& value : type.Values)
            if (!strcmp(value.Name, name))
                return &value;
        return nullptr;
    }
    Registry::~Registry()
    {
        free(_entries);
    }
    bool Registry::Register(const Module& module)
    {
        if ((module.Types.Count && !module.Types.Data) || (module.Functions.Count && !module.Functions.Data) ||
            (module.Scopes.Count && !module.Scopes.Data))
            return false;
        if (module.Types.Count > SIZE_MAX - module.Functions.Count ||
            _count > SIZE_MAX - module.Types.Count - module.Functions.Count)
            return false;
        const size_t required = _count + module.Types.Count + module.Functions.Count;
        size_t capacity = _capacity ? _capacity : 16;
        while (required > capacity / 2)
        {
            if (capacity > SIZE_MAX / 2)
                return false;
            capacity *= 2;
        }
        if (capacity > SIZE_MAX / sizeof(Entry))
            return false;
        auto* staging = static_cast<Entry*>(calloc(capacity, sizeof(Entry)));
        if (!staging)
            return false;
        size_t count = 0;
        const auto insert = [&](Id key, const char* name, const void* value, bool function) -> bool
        {
            if (!key || !name || !value || key != Hash(function ? "function:" : "type:", name))
                return false;
            size_t slot = static_cast<size_t>(key) & (capacity - 1);
            while (staging[slot].Value)
            {
                if (staging[slot].Key == key && staging[slot].IsFunction == function &&
                    !strcmp(staging[slot].Name, name))
                    return staging[slot].Value == value; // Same module registration is idempotent.
                slot = (slot + 1) & (capacity - 1);
            }
            staging[slot] = {key, name, value, function};
            ++count;
            return true;
        };
        for (size_t i = 0; i < _capacity; ++i)
            if (_entries[i].Value)
                insert(_entries[i].Key, _entries[i].Name, _entries[i].Value, _entries[i].IsFunction);
        for (const auto& type : module.Types)
            if (!insert(type.Symbol, type.Name, &type, false))
            {
                free(staging);
                return false;
            }
        for (const auto& function : module.Functions)
            if (!insert(function.Symbol, function.Signature, &function, true))
            {
                free(staging);
                return false;
            }
        free(_entries);
        _entries = staging;
        _capacity = capacity;
        _count = count;
        return true;
    }
    const Type* Registry::FindType(const char* name) const
    {
        if (!name || !_capacity)
            return nullptr;
        const Id key = Hash("type:", name);
        size_t slot = static_cast<size_t>(key) & (_capacity - 1);
        while (_entries[slot].Value)
        {
            const auto& entry = _entries[slot];
            if (!entry.IsFunction && entry.Key == key && !strcmp(entry.Name, name))
                return static_cast<const Type*>(entry.Value);
            slot = (slot + 1) & (_capacity - 1);
        }
        return nullptr;
    }
    const Function* Registry::FindFunction(const char* name) const
    {
        if (!name || !_capacity)
            return nullptr;
        const Id key = Hash("function:", name);
        size_t slot = static_cast<size_t>(key) & (_capacity - 1);
        while (_entries[slot].Value)
        {
            const auto& entry = _entries[slot];
            if (entry.IsFunction && entry.Key == key && !strcmp(entry.Name, name))
                return static_cast<const Function*>(entry.Value);
            slot = (slot + 1) & (_capacity - 1);
        }
        return nullptr;
    }
} // namespace VE_Reflect

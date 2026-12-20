#pragma once
#include "Program.h"
#include <stdint.h>

// A pass-local index. It owns key text, keeps the first occurrence and never
// outlives mutable program/source state. No global cache or invalidation policy.
class AssemblyNameIndex
{
    using Text = AssemblyProgram::Text;
    struct Entry
    {
        Text Name;
        size_t Value = SIZE_MAX;
        uint64_t Hash = 0;
    };
    VEUtils::Array<Entry> _entries;
    static uint64_t Hash(const Text& name)
    {
        uint64_t value = UINT64_C(14695981039346656037);
        for (size_t n = 0; n < name.Length(); ++n)
        {
            value ^= static_cast<unsigned char>(name[n]);
            value *= UINT64_C(1099511628211);
        }
        return value;
    }

public:
    explicit AssemblyNameIndex(size_t expected)
    {
        size_t count = 8;
        while (count / 2 < expected)
        {
            if (count > SIZE_MAX / 2)
                throw 0;
            count *= 2;
        }
        if (!_entries.Resize(count))
            throw 0;
    }
    size_t Find(const Text& name) const
    {
        const auto hash = Hash(name);
        size_t at = static_cast<size_t>(hash) & (_entries.Count() - 1);
        while (_entries[at].Value != SIZE_MAX)
        {
            const auto& entry = _entries[at];
            if (entry.Hash == hash && entry.Name.Equals(name))
                return entry.Value;
            at = (at + 1) & (_entries.Count() - 1);
        }
        return SIZE_MAX;
    }
    bool Add(const Text& name, size_t value)
    {
        const auto hash = Hash(name);
        size_t at = static_cast<size_t>(hash) & (_entries.Count() - 1);
        while (_entries[at].Value != SIZE_MAX)
        {
            const auto& entry = _entries[at];
            if (entry.Hash == hash && entry.Name.Equals(name))
                return false;
            at = (at + 1) & (_entries.Count() - 1);
        }
        auto& entry = _entries[at];
        entry.Name = name;
        entry.Value = value;
        entry.Hash = hash;
        return true;
    }
};

class AssemblyLabelIndex
{
    AssemblyNameIndex _names;

public:
    size_t Duplicate = SIZE_MAX;
    explicit AssemblyLabelIndex(const AssemblyProgram& program) : _names(program.Code.Count())
    {
        for (size_t n = 0; n < program.Code.Count(); ++n)
        {
            const auto& op = program.Code[n];
            if (op.Kind == AssemblyInstruction::Label && op.Paramiters.Count() == 1 &&
                !_names.Add(op.Paramiters[0].ParamiterText, n) && Duplicate == SIZE_MAX)
                Duplicate = n;
        }
    }
    size_t Find(const AssemblyProgram::Text& name) const
    {
        return _names.Find(name);
    }
};

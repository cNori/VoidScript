#pragma once
#include "Scanner.h"
namespace ReflectTool
{
    struct FolderResult
    {
        Json Types = Json::Arr(), Functions = Json::Arr(), Notes = Json::Arr(), Diagnostics = Json::Arr(),
             Failed = Json::Arr();
        Array<Text> Dependencies, Headers;
        Text Target;
        int Bits = 0;
        size_t Succeeded = 0;
    };
    // Open addressing keeps a full-source merge linear in the declaration count.
    struct DeclarationIndex
    {
        struct Entry
        {
            uint64_t Hash = 0;
            size_t Index = SIZE_MAX;
            Text Key;
        };
        Array<Entry> Entries;
        size_t Used = 0;
        void Grow()
        {
            auto old = static_cast<Array<Entry>&&>(Entries);
            Entries = Array<Entry>();
            Entries.Resize(old.Count() ? old.Count() * 2 : 256);
            Used = 0;
            for (const auto& item : old)
                if (item.Index != SIZE_MAX)
                    Put(item.Key, item.Index);
        }
        size_t FindKey(const Text& key) const
        {
            if (!Entries.Count())
                return SIZE_MAX;
            const auto hash = Hash(key);
            size_t at = size_t(hash) & (Entries.Count() - 1);
            while (Entries[at].Index != SIZE_MAX)
            {
                if (Entries[at].Hash == hash && Entries[at].Key.Equals(key))
                    return Entries[at].Index;
                at = (at + 1) & (Entries.Count() - 1);
            }
            return SIZE_MAX;
        }
        void Put(const Text& key, size_t value)
        {
            if (!Entries.Count() || (Used + 1) * 2 >= Entries.Count())
                Grow();
            const auto hash = Hash(key);
            size_t at = size_t(hash) & (Entries.Count() - 1);
            while (Entries[at].Index != SIZE_MAX && !Entries[at].Key.Equals(key))
                at = (at + 1) & (Entries.Count() - 1);
            if (Entries[at].Index == SIZE_MAX)
                ++Used;
            Entries[at].Key = key;
            Entries[at].Hash = hash;
            Entries[at].Index = value;
        }
    };
    inline bool ImplementationUnit(const Text& path)
    {
        return Ends(path, ".cpp") || Ends(path, ".cc") || Ends(path, ".cxx");
    }
    inline FolderResult ScanSourceFolders(Clang& clang,
                                          const Array<Text>& files,
                                          const Array<Text>& flags,
                                          const Text& output)
    {
        FolderResult result;
        DeclarationIndex types, functions;
        const Text probe = output + "/FolderScan.lifecycle.h";
        for (size_t n = 0; n < files.Count(); ++n)
        {
            const auto& file = files[n];
            AddUnique(result.Dependencies, file);
            try
            {
                Json diagnostics = Json::Arr();
                TranslationUnit unit(clang, file, flags, &diagnostics);
                Array<Text> roots;
                roots.Add(file);
                Scanner scanner(clang, unit.Handle, roots);
                scanner.Walk(clang.getTranslationUnitCursor(unit.Handle));
                // Lifecycle traits must be proven in the same include environment.
                scanner.CaptureLayoutDependencies();
                scanner.Lifecycle(file, probe, flags);
                void* target = clang.getTranslationUnitTargetInfo(unit.Handle);
                Text triple = clang.String(clang.TargetInfo_getTriple(target));
                int bits = clang.TargetInfo_getPointerWidth(target);
                clang.TargetInfo_dispose(target);
                if (result.Target.IsEmpty())
                {
                    result.Target = triple;
                    result.Bits = bits;
                }
                else if (!result.Target.Equals(triple) || result.Bits != bits)
                    throw Text("Mixed target ABI in folder scan");
                const bool cpp = ImplementationUnit(file);
                if (!cpp)
                    AddUnique(result.Headers, file);
                for (auto& record : scanner.Types.Items)
                {
                    if (cpp && Eq(record.S("kind"), "Record"))
                        record["bridge_reason"] =
                            Json::Str(Text("Implementation-only type has no includable native header"));
                    size_t old = types.FindKey(record.S("name"));
                    if (old == SIZE_MAX)
                    {
                        types.Put(record.S("name"), result.Types.Items.Count());
                        result.Types.Add(record);
                    }
                    else if (!cpp && record.S("bridge_reason").IsEmpty() && !result.Types.Items[old].S("bridge_reason").IsEmpty())
                        result.Types.Items[old] = record;
                }
                for (auto& function : scanner.Functions.Items)
                {
                    if (cpp && function.S("reason").IsEmpty())
                        function["reason"] =
                            Json::Str(Text("Implementation-only function has no includable native declaration"));
                    size_t old = functions.FindKey(function.S("signature"));
                    if (old == SIZE_MAX)
                    {
                        functions.Put(function.S("signature"), result.Functions.Items.Count());
                        result.Functions.Add(function);
                    }
                    else if (!cpp)
                        result.Functions.Items[old] = function;
                }
                for (const auto& note : scanner.Notes.Items)
                    result.Notes.Add(note);
                for (const auto& diagnostic : diagnostics.Items)
                    result.Diagnostics.Add(diagnostic);
                for (const auto& dependency : clang.Dependencies(unit.Handle))
                    AddUnique(result.Dependencies, dependency);
                ++result.Succeeded;
            }
            catch (const Text& error)
            {
                Json failure = Json::Obj();
                failure["file"] = Json::Str(file);
                failure["diagnostic"] = Json::Str(error);
                result.Failed.Add(failure);
            }
            if ((n + 1) % 25 == 0 || n + 1 == files.Count())
            {
                printf("VE_REFLECT_SCAN %zu/%zu files; %zu parsed; %zu unavailable for this context\n",
                       n + 1,
                       files.Count(),
                       result.Succeeded,
                       result.Failed.Items.Count());
                fflush(stdout);
            }
        }
        if (!result.Succeeded)
            throw Text("No C++ sources could be parsed with the selected Flax context");
        // Keep unavailable units visible rather than inventing per-type filters.
        for (const auto& failure : result.Failed.Items)
            result.Notes.Add(failure);
        return result;
    }
} // namespace ReflectTool
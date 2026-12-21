#pragma once
#include "Engine/Core/Types/String.h"
#include "Engine/Core/Collections/Array.h"
class Source;
namespace VoidScriptHost
{
    class VOIDSCRIPT_API ProjectConfiguration
    {
    public:
        struct Define
        {
            String Name, Value;
        };
        struct Snapshot
        {
            bool Executable = false, Loaded = false, Enabled = false, JustInTimeCompile = false,
                 PreferedCppCompile = false;
            uint64 Revision = 0;
            String CppCompiler, Path, Root, EngineFolder, ReflectNamespace, CppOutputFolder, ReflectOutputFolder, VASMOutputFolder,
                OutputCasheFolder, Source;
            Array<String> SourceFolders, CompilerArguments, IncludeFolders, CppLibraries, CppLinkArguments;
            Array<Define> Defines;
        };
        static bool Publish(const String& source, const String& path, String& error);
        static void Clear(const String& path);
        static Snapshot Get();
        static bool IsEnabled();
        static bool UsesJit();
        static uint64 Revision();
        static bool LoadSource(const Snapshot&,
                               const String& source,
                               const String& path,
                               Source& result,
                               Array<String>& files,
                               String& error,
                               const Array<String>* existing = nullptr);
        static bool CollectSources(const Snapshot&, Array<String>& files, String& error);
        static String Resolve(const Snapshot&, const String& path);
        static String UnitName(const String& sourcePath);
        static String CppPreamble(const Snapshot&);
        static bool SaveOutputs(
            const Snapshot&, const String& unit, const String& assembly, const String& cpp, bool full, String& error);
    };
} // namespace VoidScriptHost
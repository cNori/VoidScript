#include "ProjectConfiguration.h"
#include "NativeHeaderImports.h"
#include "Engine/Core/Types/StringView.h"
#include "Engine/Threading/Threading.h"
#include "../Core/Project/Settings.h"
#include "../Core/Text/SourceImports.h"
#include "Engine/Platform/CriticalSection.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Platform/StringUtils.h"
#include "Engine/Platform/File.h"
#include "Engine/Platform/Platform.h"
#include "Engine/Engine/Globals.h"
#include "Engine/Utilities/StringConverter.h"
#include <string.h>
namespace VoidScriptHost
{
    namespace
    {
        CriticalSection mutex;
        CriticalSection outputMutex;
        ProjectConfiguration::Snapshot current;
        using Text = VoidProjectSettings::Text;
        String Host(const Text& value)
        {
            return String(StringAnsi(value.CStr(), static_cast<int32>(value.Length())));
        }
        String Parent(String path)
        {
            path.Replace(TEXT("\\"), TEXT("/"));
            const int32 slash = path.FindLast('/');
            return slash < 0 ? String::Empty : path.Substring(0, slash);
        }
        String Argument(String value)
        {
            value.Replace(TEXT("\\"), TEXT("\\\\"));
            value.Replace(TEXT("\""), TEXT("\\\""));
            return TEXT("\"") + value + TEXT("\"");
        }
        bool Write(const String& path, const String& text, String& error)
        {
            StringAnsi existing;
            if (!File::ReadAllText(path, existing) && String(existing) == text)
                return true;
            if (FileSystem::CreateDirectory(Parent(path)))
            {
                error = TEXT("Cannot create compiler output folder: ") + Parent(path);
                return false;
            }
            String temporary = path + TEXT(".tmp");
            if (File::WriteAllText(temporary, text, Encoding::UTF8) || FileSystem::MoveFile(path, temporary, true))
            {
                error = TEXT("Cannot write compiler output: ") + path;
                return false;
            }
            return true;
        }
    } // namespace
    String ProjectConfiguration::Resolve(const Snapshot& config, const String& value)
    {
        if (value.IsEmpty())
            return String::Empty;
        String path = value;
        path.Replace(TEXT("$(ProjectPath)"), config.Root.Get());
        path.Replace(TEXT("$(EnginePath)"), config.EngineFolder.Get());
        if (FileSystem::IsRelative(path))
            path = config.Root / path;
        StringUtils::PathRemoveRelativeParts(path);
        return path;
    }
    bool ProjectConfiguration::Publish(const String& source, const String& path, String& error)
    {
        VoidProjectSettings parsed;
        Text diagnostic;
        auto utf8 = source.ToStringAnsi();
        if (!parsed.Parse(Text(utf8.Get()), diagnostic))
        {
            error = Host(diagnostic);
            return false;
        }
        if (parsed.Find("Info")->Number != 0)
        {
            error = TEXT(
                "Flax hosts VoidScript libraries, not executables. Set VoidProjectInfo.Info = 0; invoke nodes explicitly from the host.");
            return false;
        }
        Snapshot next;
        next.Loaded = true;
        next.Executable = parsed.Find("Info")->Number == 1;
        next.Path = path;
        next.Root = Parent(path);
        next.Source = source;
        const auto text = [&](const char* name)
        {
            auto* field = parsed.Find(name);
            return field ? Host(field->String) : String::Empty;
        };
        const auto flag = [&](const char* name)
        {
            auto* field = parsed.Find(name);
            return field && field->Boolean;
        };
        next.EngineFolder = Globals::StartupFolder;
        next.Enabled = flag("Enabled");
        next.JustInTimeCompile = flag("JustInTimeCompile");
        next.PreferedCppCompile = flag("PreferedCppCompile");
        next.CppOutputFolder = Resolve(next, text("CppOutputFolder"));
        next.ReflectOutputFolder = Resolve(next, text("ReflectOutputFolder"));
        next.VASMOutputFolder = Resolve(next, text("VASMOutputFolder"));
        next.OutputCasheFolder = Resolve(next, text("OutputCasheFolder"));
        if (auto* folders = parsed.Find("SourceFolders"))
            for (const auto& folder : folders->Strings)
                next.SourceFolders.Add(Resolve(next, Host(folder)));
        if (auto* args = parsed.Find("CompilerArguments"))
            for (const auto& arg : args->Strings)
            {
                String value = Host(arg);
                value.Replace(TEXT("$(ProjectPath)"), next.Root.Get());
                value.Replace(TEXT("$(EnginePath)"), next.EngineFolder.Get());
                if (value.Contains(TEXT("\n")) || value.Contains(TEXT("\r")))
                {
                    error = TEXT("Compiler arguments must be single-line values.");
                    return false;
                }
                next.CompilerArguments.Add(value);
            }
        if (auto* defines = parsed.Find("Defines"))
            for (const auto& define : defines->Pairs)
            {
                const auto tokens = Tokenizer::Tokenize(define.Name);
                size_t count = 0;
                bool valid = true;
                for (const auto& token : tokens)
                    if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                    {
                        ++count;
                        valid = valid && token.kind == Tokenizer::Token::Identifier;
                    }
                String value = Host(define.Value);
                if (count != 1 || !valid || value.Contains(TEXT("\n")) || value.Contains(TEXT("\r")))
                {
                    error = TEXT("Invalid native compiler define: ") + Host(define.Name);
                    return false;
                }
                Define item;
                item.Name = Host(define.Name);
                item.Value = value;
                next.Defines.Add(item);
            }
        next.ReflectNamespace = text("VEReflectGlobalNamespaceOverwrite");
        next.CppCompiler = text("CppCompiler");
        if (next.CppCompiler.HasChars())
            next.CppCompiler = Resolve(next, next.CppCompiler);
        if (auto* folders = parsed.Find("CppIncludeFolders"))
            for (const auto& folder : folders->Strings)
                next.IncludeFolders.Add(Resolve(next, Host(folder)));
        if (auto* libraries = parsed.Find("CppLibraries"))
            for (const auto& library : libraries->Strings)
                next.CppLibraries.Add(Resolve(next, Host(library)));
        if (auto* arguments = parsed.Find("CppLinkArguments"))
            for (const auto& argument : arguments->Strings)
            {
                String value = Host(argument);
                value.Replace(TEXT("$(ProjectPath)"), next.Root.Get());
                value.Replace(TEXT("$(EnginePath)"), next.EngineFolder.Get());
                if (value.Contains(TEXT("\n")) || value.Contains(TEXT("\r")))
                {
                    error = TEXT("Link arguments must be single-line values.");
                    return false;
                }
                next.CppLinkArguments.Add(value);
            }
        ScopeLock lock(mutex);
        next.Revision = current.Revision + 1;
        current = MoveTemp(next);
        error = String::Empty;
        return true;
    }
    void ProjectConfiguration::Clear(const String& path)
    {
        ScopeLock lock(mutex);
        if (current.Path == path)
        {
            auto revision = current.Revision + 1;
            current = Snapshot();
            current.Revision = revision;
        }
    }
    ProjectConfiguration::Snapshot ProjectConfiguration::Get()
    {
        ScopeLock lock(mutex);
        return current;
    }
    bool ProjectConfiguration::IsEnabled()
    {
        ScopeLock lock(mutex);
        return current.Loaded && current.Enabled;
    }
    bool ProjectConfiguration::UsesJit()
    {
        ScopeLock lock(mutex);
        return current.Loaded && current.Enabled && current.JustInTimeCompile;
    }
    uint64 ProjectConfiguration::Revision()
    {
        ScopeLock lock(mutex);
        return current.Revision;
    }
    bool ProjectConfiguration::LoadSource(const Snapshot& config,
                                          const String& source,
                                          const String& path,
                                          Source& result,
                                          Array<String>& files,
                                          String& error,
                                          const Array<String>* existing)
    {
        SourceImports::Host host;
        host.Context = const_cast<Snapshot*>(&config);
        host.ResolveInclude = [](void* context, const Text& from, const Source::Import& import, Text& resolved) -> bool
        {
            const auto& config = *static_cast<Snapshot*>(context);
            String request = Host(import.Path);
            Array<String> candidates;
            if (!FileSystem::IsRelative(request))
                candidates.Add(request);
            else
            {
                if (!import.IsSystem) candidates.Add(Parent(Host(from)) / request);
                if (import.IsCpp)
                {
                    for (const auto& folder : config.IncludeFolders) candidates.Add(folder / request);
                    candidates.Add(config.EngineFolder / TEXT("Source") / request);
                    String environment;
                    if (!Platform::GetEnvironmentVariable(TEXT("INCLUDE"), environment))
                    {
                        int32 first = 0;
                        for (int32 end = 0; end <= environment.Length(); ++end)
                            if (end == environment.Length() || environment[end] == ';')
                            {
                                if (end > first) candidates.Add(environment.Substring(first, end - first) / request);
                                first = end + 1;
                            }
                    }
                    for (int32 n = 0; n < config.CompilerArguments.Count(); ++n)
                    {
                        const auto& argument = config.CompilerArguments[n];
                        if ((argument == TEXT("-I") || argument == TEXT("/I") || argument == TEXT("-isystem")) && n + 1 < config.CompilerArguments.Count())
                            candidates.Add(config.CompilerArguments[++n] / request);
                        else if (argument.StartsWith(TEXT("-I")) || argument.StartsWith(TEXT("/I")))
                            candidates.Add(argument.Substring(2) / request);
                    }
                }
                for (const auto& folder : config.SourceFolders)
                    candidates.Add(folder / request);
                candidates.Add(config.Root / request);
            }
            for (auto candidate : candidates)
            {
                StringUtils::PathRemoveRelativeParts(candidate);
                if (!FileSystem::FileExists(candidate))
                    continue;
                resolved = Text(candidate.ToStringAnsi().Get());
                return true;
            }
            return false;
        };
        host.Read = [](void*, const Text& path, Text& text) -> bool
        {
            StringAnsi input;
            if (File::ReadAllText(Host(path), input))
                return false;
            text = Text(input.Get());
            return true;
        };
        host.ImportCpp = [](void* context, const Text& path, Source& imported, Text& diagnostic) -> bool
        {
            String failure;
            const bool okay = NativeHeaderImports::Load(*static_cast<Snapshot*>(context), Host(path), imported, failure);
            diagnostic = Text(failure.ToStringAnsi().Get());
            return okay;
        };
        SourceImports::Array<Text> loaded, previous;
        if(existing) for(const auto& file:*existing) previous.Add(Text(file.ToStringAnsi().Get()));
        Text diagnostic;
        String root = path.IsEmpty() ? config.Root / TEXT("Untitled.VoidScript") : Resolve(config, path);
        StringAsUTF8<> utf8(source.Get(), source.Length());
        if (!SourceImports::Load(Text(utf8.Get()), Text(root.ToStringAnsi().Get()), host, result, loaded, diagnostic, &previous))
        {
            error = Host(diagnostic);
            return false;
        }
        files.Clear();
        for (const auto& file : loaded)
            files.Add(Host(file));
        error = String::Empty;
        return true;
    }
    bool ProjectConfiguration::CollectSources(const Snapshot& config, Array<String>& files, String& error)
    {
        files.Clear();
        if (!config.Loaded)
        {
            error = TEXT("VoidProjectInfo has not been loaded.");
            return false;
        }
        for (const auto& folder : config.SourceFolders)
        {
            if (!FileSystem::DirectoryExists(folder))
                continue;
            Array<String> found;
            if (FileSystem::DirectoryGetFiles(found, folder, TEXT("*"), DirectorySearchOption::AllDirectories))
            {
                error = TEXT("Cannot scan VoidScript source folder: ") + folder;
                return false;
            }
            for (auto path : found)
            {
                if (!path.EndsWith(TEXT(".VoidScript"), StringSearchCase::IgnoreCase))
                    continue;
                FileSystem::NormalizePath(path);
                if (!files.Contains(path))
                    files.Add(path);
            }
        }
        for (int32 n = 1; n < files.Count(); ++n)
            for (int32 m = n; m > 0 && files[m] < files[m - 1]; --m)
            {
                auto value = files[m];
                files[m] = files[m - 1];
                files[m - 1] = value;
            }
        return true;
    }
    String ProjectConfiguration::UnitName(const String& path)
    {
        String name = path;
        name.Replace(TEXT("\\"), TEXT("/"));
        int32 slash = name.FindLast('/');
        if (slash >= 0)
            name = name.Substring(slash + 1);
        int32 dot = name.FindLast('.');
        if (dot > 0)
            name = name.Substring(0, dot);
        if (name.IsEmpty())
            name = TEXT("Project");
        return name;
    }
    String ProjectConfiguration::CppPreamble(const Snapshot& config)
    {
        String text;
        for (const auto& define : config.Defines)
            text += TEXT("#ifndef ") + define.Name + TEXT("\n#define ") + define.Name + TEXT(" ") + define.Value +
                    TEXT("\n#endif\n");
        return text;
    }
    bool ProjectConfiguration::SaveOutputs(
        const Snapshot& config, const String& unit, const String& assembly, const String& cpp, bool full, String& error)
    {
        ScopeLock outputLock(outputMutex);
        if (!config.Loaded)
        {
            error = TEXT("VoidProjectInfo has not been loaded.");
            return false;
        }
        if (assembly.HasChars() && config.VASMOutputFolder.HasChars() &&
            !Write(config.VASMOutputFolder / (unit + TEXT(".VoidScriptAssembly")), assembly, error))
            return false;
        if (cpp.HasChars() && config.CppOutputFolder.HasChars())
        {
            String path = config.CppOutputFolder / (unit + (full ? TEXT(".full.cpp") : TEXT(".cpp")));
            if (!Write(path, cpp, error))
                return false;
            String arguments;
            for (const auto& value : config.CompilerArguments)
                arguments += Argument(value) + TEXT("\n");
            for (const auto& define : config.Defines)
                arguments += Argument(TEXT("-D") + define.Name + TEXT("=") + define.Value) + TEXT("\n");
            for (const auto& include : config.IncludeFolders)
                arguments += Argument(TEXT("-I") + include) + TEXT("\n");
            arguments += Argument(path) + TEXT("\n");
            if (!Write(path + TEXT(".rsp"), arguments, error))
                return false;
        }
        if (config.OutputCasheFolder.HasChars())
        {
            String manifest = TEXT("VoidProject: ") + config.Path + TEXT("\n") + config.Source;
            for (const auto& folder : config.SourceFolders)
                manifest += TEXT("\nSourceFolder: ") + folder;
            Array<String> sources;
            String ignored;
            if (CollectSources(config, sources, ignored))
                for (const auto& source : sources)
                    manifest += String::Format(TEXT("\n{0}\n{1}:{2}"),
                                               source,
                                               FileSystem::GetFileLastEditTime(source).Ticks,
                                               FileSystem::GetFileSize(source));
            if (!Write(config.OutputCasheFolder / (unit + TEXT(".compile-inputs")), manifest, error))
                return false;
        }
        return true;
    }
} // namespace VoidScriptHost
#include "NativeHeaderImports.h"
#include "NativeCompilation.h"
#include "Engine/Core/Types/StringView.h"
#include "Engine/Utilities/StringConverter.h"
#include "../Core/Runtime/NativeBindings.h"
#include "Engine/Platform/Platform.h"
#include "Engine/Platform/CreateProcessSettings.h"
#include "Engine/Platform/File.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Threading/Threading.h"
#include <stdio.h>
namespace VoidScriptHost
{
    namespace
    {
        using Text = AssemblyProgram::Text;
        CriticalSection reflectionMutex;
        String Parent(String path)
        {
            path.Replace(TEXT("\\"), TEXT("/"));
            const int32 slash = path.FindLast('/');
            return slash < 0 ? String::Empty : path.Substring(0, slash);
        }
        String Quote(String text)
        {
            text.Replace(TEXT("\\"), TEXT("\\\\"));
            text.Replace(TEXT("\""), TEXT("\\\""));
            return TEXT("\"") + text + TEXT("\"");
        }
        String Key(const String& text)
        {
            uint64 value = 14695981039346656037ull;
            for (int32 n = 0; n < text.Length(); ++n)
                value = (value ^ uint16(text[n])) * 1099511628211ull;
            char number[32];
            snprintf(number, sizeof(number), "%016llx", static_cast<unsigned long long>(value));
            return String(StringAnsi(number));
        }
        struct HeaderModule : Source::NativeResource
        {
            NativeCompilation Library; // Destroyed after the registry and its borrowed descriptors.
            VoidScriptRuntime::NativeBindings Bindings;
        };
    } // namespace
    bool NativeHeaderImports::Load(const ProjectConfiguration::Snapshot& config,
                                   const String& header,
                                   Source& result,
                                   String& error)
    {
        // Reflection and linking are serialized; registered catalogues are immutable.
        ScopeLock lock(reflectionMutex);
        const String plugin = Parent(Parent(Parent(Parent(String(TEXT(__FILE__))))));
        String tool = plugin / TEXT("Binaries/Tools/VE_Reflect.exe");
        if (!FileSystem::FileExists(tool))
            tool = config.Root / TEXT("Binaries/Tools/VE_Reflect.exe");
        if (!FileSystem::FileExists(tool))
        {
            error = TEXT("Cannot find native VE_Reflect tool. Build Tools/BuildVEReflect.cmd first.");
            return false;
        }
        if (config.OutputCasheFolder.IsEmpty())
        {
            error = TEXT("Native includes require VoidProjectInfo.OutputCasheFolder.");
            return false;
        }
        const String module = TEXT("VE_Include_") + Key(header);
        const String folder = config.OutputCasheFolder / TEXT("VE_Reflect/Includes") / Key(header);
        if (FileSystem::CreateDirectory(folder))
        {
            error = TEXT("Cannot create native include cache: ") + folder;
            return false;
        }
        CreateProcessSettings process;
        process.FileName = tool;
        process.Arguments = TEXT("bind ") + Quote(header) + TEXT(" --module ") + module + TEXT(" --output ") +
                            Quote(folder) + TEXT(" --full --instance-methods --root ") + Quote(Parent(header));
        // Scripting reflection records expose Flax string views by value. Those
        // declarations live outside Engine/Scripting, in a public core header.
        const String scriptingFolder = Parent(header);
        if (scriptingFolder.EndsWith(TEXT("/Engine/Scripting"), StringSearchCase::IgnoreCase))
        {
            const String stringViews = Parent(scriptingFolder) / TEXT("Core/Types/StringView.h");
            if (FileSystem::FileExists(stringViews))
                process.Arguments += TEXT(" --root ") + Quote(stringViews);
        }
        const String nativePolicyRoot = plugin / TEXT("Source");
        const String nativePolicyHeader = nativePolicyRoot / TEXT("VoidScript/Host/NativeLifetime.h");
        if (FileSystem::FileExists(nativePolicyHeader))
            process.Arguments += TEXT(" --lifetime-hook ") + Quote(TEXT("Object=VoidScriptHost::NativeLifetime")) +
                                 TEXT(" --lifetime-header ") + Quote(nativePolicyHeader) +
                                 TEXT(" --include-root ") + Quote(nativePolicyRoot);
        if (config.Path.HasChars())
            process.Arguments += TEXT(" --project ") + Quote(config.Path);
        process.Arguments += TEXT(" --");
        for (const auto& option : config.CompilerArguments)
            process.Arguments += TEXT(" ") + Quote(option);
        for (const auto& define : config.Defines)
            process.Arguments += TEXT(" ") + Quote(TEXT("-D") + define.Name +
                                                   (define.Value.IsEmpty() ? String::Empty : TEXT("=") + define.Value));
        for (const auto& include : config.IncludeFolders)
            process.Arguments += TEXT(" ") + Quote(TEXT("-I") + include);
        process.WorkingDirectory = config.Root;
        process.HiddenWindow = true;
        process.WaitForEnd = true;
        process.LogOutput = false;
        process.SaveOutput = true;
        const int32 status = Platform::CreateProcess(process);
        const String output =
            process.Output.Count() ? String(process.Output.Get(), process.Output.Count()) : String::Empty;
        File::WriteAllText(folder / TEXT("reflection.log"), output, Encoding::UTF8);
        if (status != 0)
        {
            error = String::Format(
                TEXT("C/C++ include reflection failed ({0}): {1}\n{2}"), status, header, output.Left(12000));
            return false;
        }
        const String scriptPath = folder / (module + TEXT(".VoidScript"));
        String script;
        if (File::ReadAllText(scriptPath, script))
        {
            error = TEXT("Reflection did not produce source declarations for ") + header;
            return false;
        }
        String code =
            TEXT("#include ") + Quote(folder / (module + TEXT(".reflect.cpp"))) + TEXT("\n#include ") +
            Quote(folder / (module + TEXT(".source.cpp"))) +
            TEXT(
                "\nextern \"C\" __declspec(dllexport) const VE_Reflect::Module* VE_ImportedModule(){return VE_Reflect_Get_") +
            module + TEXT("();}\n");
        // Generated bridge C++ uses the same include roots, definitions and link libraries as generated scripts.
        auto nativeConfig = config;
        nativeConfig.OutputCasheFolder = folder;
        nativeConfig.IncludeFolders.Add(plugin / TEXT("Source/VE_Reflect"));
        nativeConfig.IncludeFolders.Add(nativePolicyRoot);
        Source::NativeOwner owner(new HeaderModule());
        auto* resource = static_cast<HeaderModule*>(owner.Get());
        if (!resource->Library.Build(nativeConfig, code, error) || !resource->Library.OpenLibrary(error))
            return false;
        using Getter = const VE_Reflect::Module* (*)();
        const auto getter = reinterpret_cast<Getter>(resource->Library.Symbol("VE_ImportedModule"));
        if (!getter || !getter())
        {
            error = TEXT("Native include bridge is missing its reflection module export.");
            return false;
        }
        StringAnsi nativeNamespace(config.ReflectNamespace);
        resource->Bindings.AddModule(*getter(), nullptr, nullptr, nativeNamespace.Get());
        StringAsUTF8<> utf8(script.Get(), script.Length());
        result.Parshe(Text(utf8.Get()));
        if (result.HasErrors())
        {
            error = TEXT("Generated native include declarations failed to parse: ") + header;
            return false;
        }
        const auto mark = [&](auto&& self, const Source::Anchor& anchor) -> void
        {
            if (auto* container = dynamic_cast<IContainer*>(anchor.Get()))
            {
                container->NativeCatalogue = &resource->Bindings;
                container->IsReadOnlySource = true;
                for (const auto& child : container->Declarations)
                    self(self, child);
            }
        };
        for (const auto& anchor : result.Anchors)
            mark(mark, anchor);
        Text failure;
        if (!resource->Bindings.Project(result, failure))
        {
            error = String(StringAnsi(failure.CStr()));
            return false;
        }
        StringAsUTF8<> diagnosticPath(scriptPath.Get(), scriptPath.Length());
        resource->DiagnosticSourcePath = Text(diagnosticPath.Get());
        result.NativeResources.Add(owner);
        return true;
    }
} // namespace VoidScriptHost

// Flax adapter for native compiler invocation, module caching and DLL lifetime.
#include "NativeCompilation.h"
#include <stdio.h>
#include "Engine/Core/Types/StringView.h"
#include "Engine/Engine/Globals.h"
#include "Engine/Platform/Platform.h"
#include "Engine/Platform/CreateProcessSettings.h"
#include "Engine/Platform/File.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Threading/Threading.h"
#include "Engine/Core/Types/Guid.h"
#if PLATFORM_WINDOWS
#include "Engine/Platform/Win32/IncludeWindowsHeaders.h"
extern "C" IMAGE_DOS_HEADER __ImageBase;
#endif
namespace VoidScriptHost
{
    namespace
    {
        CriticalSection compilerMutex;
        String Parent(String path)
        {
            path.Replace(TEXT("\\"), TEXT("/"));
            int32 at = path.FindLast('/');
            return at < 0 ? String::Empty : path.Substring(0, at);
        }
        String Extension(String path, const Char* extension)
        {
            int32 at = path.FindLast('.');
            return (at < 0 ? path : path.Substring(0, at)) + extension;
        }
        String Quoted(String value)
        {
            value.Replace(TEXT("\\"), TEXT("\\\\"));
            value.Replace(TEXT("\""), TEXT("\\\""));
            return TEXT("\"") + value + TEXT("\"");
        }
        uint64 Hash(const String& value, uint64 hash = 14695981039346656037ull)
        {
            for (int32 n = 0; n < value.Length(); ++n)
                hash = (hash ^ uint16(value[n])) * 1099511628211ull;
            return hash;
        }
        String Fingerprint(const String& text)
        {
            char bytes[32];
            snprintf(bytes, sizeof(bytes), "%016llx", static_cast<unsigned long long>(Hash(text)));
            return String(StringAnsi(bytes));
        }
        bool Write(const String& path, const String& text, String& diagnostic)
        {
            if (File::WriteAllText(path, text, Encoding::UTF8))
            {
                diagnostic = TEXT("Cannot write native build input: ") + path;
                return false;
            }
            return true;
        }
        String FindCompiler()
        {
            String value;
            if (!Platform::GetEnvironmentVariable(TEXT("VOID_SCRIPT_CPP_COMPILER"), value) &&
                FileSystem::FileExists(value))
                return value;
#if PLATFORM_WINDOWS
            const Char* versions[] = {TEXT("18"), TEXT("2022"), TEXT("2026"), TEXT("2019")};
            const Char* editions[] = {TEXT("Community"), TEXT("Professional"), TEXT("Enterprise"), TEXT("BuildTools")};
            const Char* roots[] = {TEXT("C:/Program Files/Microsoft Visual Studio"),
                                   TEXT("C:/Program Files (x86)/Microsoft Visual Studio")};
            for (auto* root : roots)
                for (auto* version : versions)
                    for (auto* edition : editions)
                    {
                        String path = String(root) / version / edition / TEXT("VC/Tools/Llvm/x64/bin/clang++.exe");
                        if (FileSystem::FileExists(path))
                            return path;
                    }
            value = TEXT("C:/Program Files/LLVM/bin/clang++.exe");
            if (FileSystem::FileExists(value))
                return value;
#endif
            return String::Empty;
        }
        String ThisModule()
        {
#if PLATFORM_WINDOWS
            wchar_t path[32768];
            DWORD count = GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), path, 32768);
            if (count && count < 32768)
                return String(path, static_cast<int32>(count));
#endif
            return String::Empty;
        }
        String SdkRoot()
        {
            String path(TEXT(__FILE__));
            return Parent(Parent(path));
        }
        String EngineRoot()
        {
            String path = Parent(Platform::GetExecutableFilePath());
            for (int n = 0; n < 8 && path.Length() > 3; ++n)
            {
                if (FileSystem::DirectoryExists(path / TEXT("Source/Engine")))
                    return path;
                path = Parent(path);
            }
            return String::Empty;
        }
        String DependencyState(const String& dependencyFile)
        {
            String text;
            if (File::ReadAllText(dependencyFile, text))
                return String::Empty;
            text.Replace(TEXT("\\\r\n"), TEXT(" "));
            text.Replace(TEXT("\\\n"), TEXT(" "));
            int32 colon = text.Find(TEXT(": "));
            if (colon < 0)
                return String::Empty;
            text = text.Substring(colon + 2);
            String result, word;
            const auto append = [&]()
            {
                if (word.IsEmpty())
                    return;
                String contents;
                if (File::ReadAllText(word, contents))
                {
                    result = String::Empty;
                    return;
                }
                result += word + TEXT("\n") + Fingerprint(contents) + TEXT("\n");
            };
            for (int32 n = 0; n <= text.Length(); ++n)
            {
                Char ch = n < text.Length() ? text[n] : ' ';
                if (ch == '\\' && n + 1 < text.Length() &&
                    (text[n + 1] == ' ' || text[n + 1] == '\t' || text[n + 1] == '#' || text[n + 1] == '\\'))
                {
                    word.Append(text[++n]);
                    continue;
                }
                if (ch == ' ' || ch == '\r' || ch == '\n' || ch == '\t')
                {
                    if (word.HasChars())
                    {
                        append();
                        if (result.IsEmpty())
                            return result;
                        word = String::Empty;
                    }
                }
                else
                    word.Append(ch);
            }
            return result;
        }
    } // namespace
    NativeCompilation::~NativeCompilation()
    {
        Close();
    }
    void NativeCompilation::Close()
    {
        if (_api && _context)
            _api->Release(_context);
        _context = nullptr;
        _api = nullptr;
        if (_library)
            Platform::FreeLibrary(_library);
        _library = nullptr;
        if (_instance.HasChars())
            FileSystem::DeleteFile(_instance);
        _instance = String::Empty;
    }
    bool NativeCompilation::Build(const ProjectConfiguration::Snapshot& config,
                                  const String& source,
                                  String& diagnostic,
                                  bool cachedOnly)
    {
        diagnostic = String::Empty;
#if !PLATFORM_WINDOWS
        diagnostic = TEXT("Runtime native compilation currently requires the Windows host; using the interpreter.");
        return false;
#else
        if (config.OutputCasheFolder.IsEmpty() || config.CppOutputFolder.IsEmpty())
        {
            diagnostic = TEXT("Native compilation needs CppOutputFolder and OutputCasheFolder.");
            return false;
        }
        String compiler = config.CppCompiler.HasChars() ? config.CppCompiler : FindCompiler();
        if (compiler.IsEmpty() || !FileSystem::FileExists(compiler))
        {
            diagnostic = TEXT("Cannot find clang++; set VoidProjectInfo.CppCompiler.");
            return false;
        }
        String engine = config.EngineFolder.HasChars() ? config.EngineFolder : EngineRoot(), sdk = SdkRoot();
        String options = TEXT("-std=c++14\n-O2\n-shared\n-fms-extensions\n-fms-runtime-lib=dll\n");
        // Host ABI defaults are separate from configurable project definitions.
        options +=
            TEXT("--target=x86_64-pc-windows-msvc\n-DPLATFORM_WINDOWS=1\n-DPLATFORM_WIN32=1\n-DWIN32=1\n-DWIN64=1\n");
#if USE_EDITOR
        options += TEXT("-DUSE_EDITOR=1\n");
#endif
#if BUILD_DEBUG
        options += TEXT("-DBUILD_DEBUG=1\n");
#elif BUILD_RELEASE
        options += TEXT("-DBUILD_RELEASE=1\n");
#else
        options += TEXT("-DBUILD_DEVELOPMENT=1\n");
#endif
#if PLATFORM_SIMD_SSE4_2
        options += TEXT("-msse4.2\n");
#endif
        for (const auto& arg : config.CompilerArguments)
            options += Quoted(arg) + TEXT("\n");
        for (const auto& define : config.Defines)
            options += Quoted(TEXT("-D") + define.Name + TEXT("=") + define.Value) + TEXT("\n");
        const Char* imports[] = {TEXT("VOIDSCRIPT_API"), TEXT("VE_REFLECT_API"), TEXT("FLAXENGINE_API")};
        for (auto* name : imports)
        {
            options += Quoted(TEXT("-U") + String(name)) + TEXT("\n") +
                       Quoted(TEXT("-D") + String(name) + TEXT("=__declspec(dllimport)")) + TEXT("\n");
        }
        options += Quoted(TEXT("-I") + sdk) + TEXT("\n") + Quoted(TEXT("-I") + Parent(sdk)) + TEXT("\n");
        if (engine.HasChars())
            options += Quoted(TEXT("-I") + engine / TEXT("Source")) + TEXT("\n") +
                       Quoted(TEXT("-I") + engine / TEXT("Source/ThirdParty")) + TEXT("\n");
        for (const auto& folder : config.IncludeFolders)
            options += Quoted(TEXT("-I") + folder) + TEXT("\n");
        Array<String> libraries = config.CppLibraries;
        String hostLibrary = Extension(ThisModule(), TEXT(".lib")),
               engineLibrary = Extension(Platform::GetExecutableFilePath(), TEXT(".lib"));
        if (FileSystem::FileExists(hostLibrary))
            libraries.Add(hostLibrary);
        if (FileSystem::FileExists(engineLibrary))
            libraries.Add(engineLibrary);
        String linkKey;
        for (const auto& library : libraries)
        {
            options += Quoted(library) + TEXT("\n");
            linkKey += String::Format(TEXT("{0}:{1}:{2}\n"),
                                      library,
                                      FileSystem::GetFileLastEditTime(library).Ticks,
                                      FileSystem::GetFileSize(library));
        }
        for (const auto& argument : config.CppLinkArguments)
            options += Quoted(argument) + TEXT("\n");
        String key = Fingerprint(source + options + compiler +
                                 String::Format(TEXT("{0}:{1}"),
                                                FileSystem::GetFileLastEditTime(compiler).Ticks,
                                                FileSystem::GetFileSize(compiler)) +
                                 linkKey);
        String folder = config.OutputCasheFolder / TEXT("Native") / key;
        if (cachedOnly)
        {
            String binary = folder / TEXT("module.dll"), saved,
                   dependencies = DependencyState(folder / TEXT("module.d"));
            if (FileSystem::FileExists(binary) && dependencies.HasChars() &&
                !File::ReadAllText(folder / TEXT("module.inputs"), saved) && saved == dependencies)
            {
                _binary = binary;
                return true;
            }
            return false;
        }
        ScopeLock lock(compilerMutex);
        if (FileSystem::CreateDirectory(folder))
        {
            diagnostic = TEXT("Cannot create native cache: ") + folder;
            return false;
        }
        String cpp = folder / TEXT("module.cpp"), binary = folder / TEXT("module.dll"), dep = folder / TEXT("module.d"),
               stamp = folder / TEXT("module.inputs"), rsp = folder / TEXT("module.rsp");
        String saved;
        String dependencies = DependencyState(dep);
        if (FileSystem::FileExists(binary) && dependencies.HasChars() && !File::ReadAllText(stamp, saved) &&
            saved == dependencies)
        {
            _binary = binary;
            return true;
        }
        if (!Write(cpp, source, diagnostic))
            return false;
        options +=
            TEXT("-MMD\n-MF\n") + Quoted(dep) + TEXT("\n") + Quoted(cpp) + TEXT("\n-o\n") + Quoted(binary) + TEXT("\n");
        if (!Write(rsp, options, diagnostic))
            return false;
        CreateProcessSettings process;
        process.FileName = compiler;
        process.Arguments = TEXT("@") + Quoted(rsp);
        process.WorkingDirectory = config.Root;
        process.HiddenWindow = true;
        process.WaitForEnd = true;
        process.LogOutput = false;
        process.SaveOutput = true;
        int32 status = Platform::CreateProcess(process);
        if (process.Output.Count())
            diagnostic = String(process.Output.Get(), process.Output.Count());
        String compilerOutput = diagnostic;
        String logError;
        Write(folder / TEXT("compiler.log"), compilerOutput, logError);
        if (status != 0 || !FileSystem::FileExists(binary))
        {
            diagnostic = String::Format(TEXT("Native C++ compilation failed ({0}); details: {1}\n{2}"),
                                        status,
                                        folder / TEXT("compiler.log"),
                                        diagnostic.Left(12000));
            return false;
        }
        dependencies = DependencyState(dep);
        if (dependencies.HasChars())
            Write(stamp, dependencies, diagnostic);
        _binary = binary;
        return true;
#endif
    }
    bool NativeCompilation::OpenLibrary(String& diagnostic)
    {
        if (_library)
            return true;
        if (_binary.IsEmpty())
            return false;
        Guid id;
        Platform::CreateGuid(id);
        _instance = Parent(_binary) / (TEXT("instance-") + id.ToString(Guid::FormatType::N) + TEXT(".dll"));
        if (FileSystem::CopyFile(_instance, _binary))
        {
            diagnostic = TEXT("Cannot create isolated native module instance.");
            return false;
        }
        _library = Platform::LoadLibrary(_instance.Get());
        if (!_library)
        {
            diagnostic = TEXT("Cannot load native module or its dependencies: ") + _instance;
            Close();
            return false;
        }
        return true;
    }
    void* NativeCompilation::Symbol(const char* name) const
    {
        return _library ? Platform::GetProcAddress(_library, name) : nullptr;
    }
    bool NativeCompilation::Load(void* heap, String& diagnostic)
    {
        if (Ready())
            return true;
        if (!OpenLibrary(diagnostic))
            return false;
        auto getter = reinterpret_cast<VE_GetNativeModule>(Platform::GetProcAddress(_library, "VE_GetNativeModule_v2"));
        const VE_NativeModule* api = getter ? getter() : nullptr;
        if (!VE_NativeModule::Valid(api))
        {
            diagnostic = TEXT("Native module has a missing or incompatible ABI.");
            Close();
            return false;
        }
        _api = api;
        if (api->BindMemory)
            api->BindMemory(heap);
        _context = api->Create();
        if (!_context)
        {
            diagnostic = TEXT("Native module context initialization failed.");
            Close();
            return false;
        }
        return true;
    }
} // namespace VoidScriptHost
#include "FinalCompiler.h"
#include "Host/ProjectConfiguration.h"
#include "Host/EngineBindings.h"
#include "Core/Graph/CppGenerator.h"

#include "Engine/Platform/File.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Platform/CriticalSection.h"
#include "Engine/Threading/Threading.h"
#include "Editor/Cooker/GameCooker.h"
namespace
{
    using Config = VoidScriptHost::ProjectConfiguration;
    using Text = AssemblyProgram::Text;
    using CookPreparation = void (*)();
    CriticalSection cookPreparationLock;
    CookPreparation cookPreparation = nullptr;

    void PrepareBeforeGameBuild(GameCooker::EventType type)
    {
        if (type != GameCooker::EventType::BuildStarted)
            return;
        ScopeLock lock(cookPreparationLock);
        if (cookPreparation)
            cookPreparation();
    }
    String Host(const Text& value)
    {
        return String(StringAnsi(value.CStr()));
    }
} // namespace
bool FinalCompiler::Prepare(const String& outputFolder, String& cppPath,
                            Array<String>& dependencies, String& error)
{
    const auto config = Config::Get();
    dependencies.Clear();
    cppPath = String::Empty;
    if (!config.Loaded)
    {
        error = TEXT("Load VoidProjectInfo before cooking.");
        return false;
    }
    Array<String> files;
    if (!Config::CollectSources(config, files, error))
        return false;
    Source source;
    for (const auto& file : files)
    {
        if (dependencies.Contains(file))
            continue;
        String input;
        if (File::ReadAllText(file, input))
        {
            error = TEXT("Cannot read VoidScript source: ") + file;
            return false;
        }
        Source unit;
        Array<String> loaded;
        if (!Config::LoadSource(config, input, file, unit, loaded, error, &dependencies))
            return false;
        for (const auto& dependency : loaded)
            if (!dependencies.Contains(dependency))
                dependencies.Add(dependency);
        for (const auto& anchor : unit.Anchors)
            source.Anchors.Add(anchor);
        for (const auto& header : unit.CppIncludes)
            source.CppIncludes.Add(header);
        for (const auto& resource : unit.NativeResources)
            source.NativeResources.Add(resource);
    }
    source = VoidScriptHost::EngineBindings::Compose(source, false);
    if (source.HasErrors())
    {
        error = TEXT("Could not parse the generated Flax bindings.");
        return false;
    }
    Text failure;
    if (!VoidScriptHost::EngineBindings::Project(source, failure))
    {
        error = Host(failure);
        return false;
    }
    auto module = NodeLowerer::LowerModule(source, true, nullptr, false, false, AssemblyValidator::Storage::NativeCpp);
    if (!module.Success)
    {
        error = Host(module.Error);
        return false;
    }
    CppGenerator::Options options;
    options.FinalCompile = true;
    options.EmitCookedModule = true;
    options.EmitProgramMain = false;
    options.NativeLifetimePolicy = Text("VoidScriptHost::NativeLifetime");
    options.NativeLifetimeHeader = Text("Host/NativeLifetime.h");
    // These callbacks remain externally callable in a library build. Other bodies
    // are retained only through dependency reachability and explicit exports.
    for (const auto& function : module.Functions)
        if (!function.IsExternal && !function.IsAsync)
            if (function.Name.Equals(Text("main")) || function.Name.Equals(Text("Make")) ||
                function.Name.Equals(Text("Tick")) || function.Name.Equals(Text("Draw")) ||
                function.Name.Equals(Text("Destroy")) || function.IsExported)
            {
                Text name = function.Owner;
                name.Append(".");
                name.Append(function.Name);
                options.Roots.Add(name);
            }
    options.Native = [](void*, const AssemblyProgram::Callee& callee, Text& diagnostic)
    { return VoidScriptHost::EngineBindings::ResolveNative(callee, diagnostic); };
    auto result = CppGenerator::Generate(module, source, options);
    if (!result.Success)
    {
        error = Host(result.Error);
        return false;
    }
    const String folder = config.CppOutputFolder.HasChars() ? config.CppOutputFolder / TEXT("Cooked") : outputFolder;
    if (!FileSystem::DirectoryExists(folder) && FileSystem::CreateDirectory(folder))
    {
        error = TEXT("Cannot create cooked C++ output folder: ") + folder;
        return false;
    }
    cppPath = folder / TEXT("Project.cpp");
    if (File::WriteAllText(cppPath, Host(result.Source), Encoding::UTF8))
    {
        error = TEXT("Cannot write final C++: ") + cppPath;
        cppPath = String::Empty;
        return false;
    }
    dependencies.Add(config.Path);
    for (const auto& folder : config.SourceFolders)
        dependencies.Add(folder);
    error = String::Empty;
    return true;
}

void FinalCompiler::SetCookPreparation(void* callback)
{
    ScopeLock lock(cookPreparationLock);
    if (!cookPreparation && callback)
        GameCooker::OnEvent.Bind<PrepareBeforeGameBuild>();
    else if (cookPreparation && !callback)
        GameCooker::OnEvent.Unbind<PrepareBeforeGameBuild>();
    cookPreparation = reinterpret_cast<CookPreparation>(callback);
}

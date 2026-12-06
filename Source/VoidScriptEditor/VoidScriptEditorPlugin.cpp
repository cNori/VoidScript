#include "VoidScriptEditorPlugin.h"
#include "Engine/Core/Log.h"

VoidScriptEditorPlugin::VoidScriptEditorPlugin(const SpawnParams& params)
    : EditorPlugin(params)
{
    _description.Name = TEXT("VoidScript Editor");
    _description.Category = TEXT("Scripting");
    _description.Description = TEXT("Native Flax editor host for VoidScript.");
    _description.Version = Version(0, 0, 1);
    _description.RepositoryUrl = TEXT("https://github.com/cNori/VoidScript");
}

void VoidScriptEditorPlugin::Initialize()
{
    EditorPlugin::Initialize();
    LOG(Info, "VoidScript native editor plugin initialized.");
}

void VoidScriptEditorPlugin::Deinitialize()
{
    EditorPlugin::Deinitialize();
}

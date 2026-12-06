#include "VoidScriptPlugin.h"
#include "Engine/Core/Log.h"

VoidScriptPlugin::VoidScriptPlugin(const SpawnParams& params)
    : GamePlugin(params)
{
    _description.Name = TEXT("VoidScript");
    _description.Category = TEXT("Scripting");
    _description.Description = TEXT("Native Flax host for VoidScript.");
    _description.Version = Version(0, 0, 1);
    _description.IsAlpha = true;
    _description.RepositoryUrl = TEXT("https://github.com/cNori/VoidScript");
}

void VoidScriptPlugin::Initialize()
{
    GamePlugin::Initialize();
    LOG(Info, "VoidScript native runtime plugin initialized.");
}

void VoidScriptPlugin::Deinitialize()
{
    GamePlugin::Deinitialize();
}

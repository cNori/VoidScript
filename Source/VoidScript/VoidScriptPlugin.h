#pragma once

#include "Engine/Scripting/Plugins/GamePlugin.h"

/// <summary>Flax runtime host for the standalone VoidScript language.</summary>
API_CLASS(Namespace = "VoidScript") class VOIDSCRIPT_API VoidScriptPlugin : public GamePlugin
{
    DECLARE_SCRIPTING_TYPE(VoidScriptPlugin);

public:
    void Initialize() override;
    void Deinitialize() override;
};

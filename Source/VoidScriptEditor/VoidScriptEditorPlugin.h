#pragma once

#include "Engine/Scripting/Plugins/EditorPlugin.h"

/// <summary>Flax editor host for VoidScript text, node and rendering integration.</summary>
API_CLASS(Namespace = "VoidScript") class VOIDSCRIPTEDITOR_API VoidScriptEditorPlugin : public EditorPlugin
{
    DECLARE_SCRIPTING_TYPE(VoidScriptEditorPlugin);

public:
    void Initialize() override;
    void Deinitialize() override;
};

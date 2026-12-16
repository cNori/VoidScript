#pragma once
#include "VEInterpreter.h"
#include "Engine/Scripting/ScriptingObjectReference.h"

class SceneRenderTask;
class RenderTask;
class GPUContext;

/// Adds a Render2D Draw event to the generic VoidScript interpreter component.
API_CLASS(Namespace="VoidScript",Attributes="FlaxEngine.Category(\"VoidScript\")")
class VOIDSCRIPT_API VoidScriptScreenScript : public VEInterpreter
{
    API_AUTO_SERIALIZATION();
    DECLARE_SCRIPTING_TYPE(VoidScriptScreenScript);
private:
    ScriptingObjectReference<SceneRenderTask> _task;
    uint32 _drawCommands=0;
    void AttachTask();
    void DetachTask();
    void DrawOutput(RenderTask* task,GPUContext* context);
public:
    ~VoidScriptScreenScript() override;
    /// Linked screen/render API call sites in Draw, not runtime calls or GPU submissions.
    API_PROPERTY() uint32 GetDrawCommandsLastFrame() const;
    void OnEnable() override;
    void OnDisable() override;
    void OnUpdate() override;
};

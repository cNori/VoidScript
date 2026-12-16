#include "VoidScriptScreenScript.h"
#include "Engine/Graphics/RenderTask.h"
#include "Engine/Render2D/Render2D.h"
#include "Engine/Threading/Threading.h"

VoidScriptScreenScript::VoidScriptScreenScript(const SpawnParams& params) : VEInterpreter(params)
{
    GraphName=TEXT("");
}
VoidScriptScreenScript::~VoidScriptScreenScript() { DetachTask(); }
uint32 VoidScriptScreenScript::GetDrawCommandsLastFrame() const { ScopeLock lock(_mutex); return _drawCommands; }
void VoidScriptScreenScript::AttachTask()
{
    auto* task=MainRenderTask::Instance; if (_task.Get()==task) return;
    DetachTask(); _task=task;
    if (task) task->End.Bind<VoidScriptScreenScript,&VoidScriptScreenScript::DrawOutput>(this);
}
void VoidScriptScreenScript::DetachTask()
{ if (_task) _task->End.Unbind<VoidScriptScreenScript,&VoidScriptScreenScript::DrawOutput>(this); _task=nullptr; }
void VoidScriptScreenScript::OnEnable() { VEInterpreter::OnEnable(); AttachTask(); }
void VoidScriptScreenScript::OnDisable()
{
    DetachTask();
    VEInterpreter::OnDisable();
    ScopeLock lock(_mutex); _drawCommands=0;
}
void VoidScriptScreenScript::OnUpdate() { AttachTask(); VEInterpreter::OnUpdate(); }
void VoidScriptScreenScript::DrawOutput(RenderTask* task,GPUContext* context)
{
    ScopeLock lock(_mutex); _drawCommands=0;
    if (!IsRunningLocked() || !HasEntryLocked("Draw") || !context || !task) return;
    auto* sceneTask=static_cast<SceneRenderTask*>(task);
    auto* output=sceneTask->GetOutputView(); const auto viewport=sceneTask->GetOutputViewport();
    if (!output || viewport.Width<=0 || viewport.Height<=0) return;
    Render2D::Begin(context,output,nullptr,viewport);
    const bool success=ExecuteLocked(TEXT("Draw"));
    Render2D::End();
    if (success) _drawCommands=CountCallSitesLocked("Draw","FlaxEngine.Render2D.")+CountCallSitesLocked("Draw","Render2D.")+CountCallSitesLocked("Draw","VoidScript.Screen.");
}

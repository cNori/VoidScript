#include "EditorWindowBridge.h"
#include "Engine/Core/Collections/Array.h"
#include "Engine/Render2D/Render2D.h"
namespace
{
Array<VEEditorDockWindow*> windows;
bool hostAvailable=false;
VEEditorDockWindow* Find(int handle){return handle>0&&handle<=windows.Count()?windows[handle-1]:nullptr;}
}
Delegate<int> VEEditorWindowBridge::ShowRequested;
Delegate<int> VEEditorWindowBridge::CloseRequested;
VEEditorDockWindow::VEEditorDockWindow(){windows.Add(this);_handle=windows.Count();}
VEEditorDockWindow::~VEEditorDockWindow(){Close();if(_handle>0)windows[_handle-1]=nullptr;}
bool VEEditorDockWindow::Show(int mode)
{
    if(!hostAvailable||!_handle)return false;
    _mode=mode;_open=true;VEEditorWindowBridge::ShowRequested(_handle);return _open;
}
bool VEEditorDockWindow::ShowDocked(){return Show(1);}
bool VEEditorDockWindow::ShowFloating(){return Show(0);}
void VEEditorDockWindow::Close()
{
    if(!_open)return;_open=false;
    VEEditorWindowBridge::CloseRequested(_handle);
    Closed();
}
void VEEditorWindowBridge::SetHostAvailable(bool available){hostAvailable=available;}
bool VEEditorWindowBridge::IsOpen(int handle){auto* window=Find(handle);return window&&window->_open;}
int VEEditorWindowBridge::GetMode(int handle){auto* window=Find(handle);return window?window->_mode:1;}
float VEEditorWindowBridge::GetWidth(int handle){auto* window=Find(handle);return window?window->_width:0;}
float VEEditorWindowBridge::GetHeight(int handle){auto* window=Find(handle);return window?window->_height:0;}
String VEEditorWindowBridge::GetTitle(int handle){return Find(handle)?TEXT("VoidScript UI"):String::Empty;}
void VEEditorWindowBridge::Render(int handle,float width,float height)
{
    auto* window=Find(handle);if(!window||!window->_open||!Render2D::IsRendering())return;
    if(width<=0||height<=0)return;
    window->_width=width;window->_height=height;
    window->Draw();
}
void VEEditorWindowBridge::Tick(int handle,float deltaTime)
{auto* window=Find(handle);if(window&&window->_open){window->Update(deltaTime);}}
void VEEditorWindowBridge::NotifyClosed(int handle)
{auto* window=Find(handle);if(window&&window->_open){window->_open=false;window->Closed();}}

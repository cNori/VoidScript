#pragma once
#include "../Core/Export.h"
#include "Engine/Core/Delegate.h"
#include "Engine/Scripting/ScriptingType.h"
#include "Engine/Core/Types/String.h"

class VEEditorWindowBridge;

// Native window model. The editor supplies the C# docking shell; UI code binds
// these ordinary native delegates through generated VoidScript declarations.
class VOID_SCRIPT_CORE_API VEEditorDockWindow
{
    friend class VEEditorWindowBridge;
    int _handle=0,_mode=1;
    float _width=1000,_height=700;
    bool _open=false;
    bool Show(int mode);
public:
    Delegate<> Draw;
    Delegate<float> Update;
    Delegate<> Closed;
    VEEditorDockWindow();
    ~VEEditorDockWindow();
    VEEditorDockWindow(const VEEditorDockWindow&)=delete;
    VEEditorDockWindow& operator=(const VEEditorDockWindow&)=delete;
    bool ShowDocked();
    bool ShowFloating();
    void Close();
    bool IsOpen() const{return _open;}
    float GetWidth() const{return _width;}
    float GetHeight() const{return _height;}
    int GetHandle() const{return _handle;}
};

// Only this boundary knows about the managed editor host. It contains no layout,
// widgets or script-specific rendering. Calls and callbacks run on the UI thread.
API_CLASS(Static, Namespace="VoidScript") class VOIDSCRIPT_API VEEditorWindowBridge
{
    DECLARE_SCRIPTING_TYPE_NO_SPAWN(VEEditorWindowBridge);
public:
    /// <summary>Requests creation, docking or activation of an editor shell.</summary>
    API_EVENT() static Delegate<int> ShowRequested;
    /// <summary>Requests closing the editor shell for a native model.</summary>
    API_EVENT() static Delegate<int> CloseRequested;
    /// <summary>Registers whether the editor docking host is available.</summary>
    API_FUNCTION() static void SetHostAvailable(bool available);
    /// <summary>Returns whether the requested native window model is open.</summary>
    API_FUNCTION() static bool IsOpen(int handle);
    /// <summary>Returns zero for floating or one for a docked tab.</summary>
    API_FUNCTION() static int GetMode(int handle);
    /// <summary>Returns the last known content width in UI coordinates.</summary>
    API_FUNCTION() static float GetWidth(int handle);
    /// <summary>Returns the last known content height in UI coordinates.</summary>
    API_FUNCTION() static float GetHeight(int handle);
    /// <summary>Returns the native window model title.</summary>
    API_FUNCTION() static String GetTitle(int handle);
    /// <summary>Updates the content bounds and invokes the native Draw delegate.</summary>
    API_FUNCTION() static void Render(int handle,float width,float height);
    /// <summary>Invokes the native Update delegate with the editor delta time.</summary>
    API_FUNCTION() static void Tick(int handle,float deltaTime);
    /// <summary>Notifies the native model that its editor shell was closed.</summary>
    API_FUNCTION() static void NotifyClosed(int handle);
};

#pragma once
#include "Engine/Scripting/ScriptingObject.h"
#include "Engine/Core/Collections/Array.h"
#include "Engine/Core/Delegate.h"

/// Native registration for the .VoidAsset source-record file format.
/// The caller owns this object. Register/unregister and callbacks run on the editor thread.
API_CLASS(Namespace = "VoidScript") class VOIDSCRIPT_API VEContentFileProxy : public ScriptingObject
{
    DECLARE_SCRIPTING_TYPE(VEContentFileProxy);
    int32 _handle = 0;
    String _typeTag, _displayName, _newItemName, _lastError;
    Array<byte> _defaultSnapshot;

public:
    ~VEContentFileProxy() override;
    /// Register the exact saved Tag value. Duplicate tags are rejected; registration survives managed-host detachment.
    API_FUNCTION() bool Register(const String& typeTag, const String& displayName, const String& newItemName);
    /// Remove this registration; existing files are retained and become unregistered content items.
    API_FUNCTION() void Unregister();
    /// Get whether this object owns a registration.
    API_FUNCTION() bool IsRegistered() const;
    /// Get the registration identifier. Identifiers are never reused.
    API_FUNCTION() int32 GetHandle() const;
    /// Get the exact Tag used to select this handler.
    API_FUNCTION() String GetTypeTag() const;
    /// Get the content browser label.
    API_FUNCTION() String GetDisplayName() const;
    /// Get the default filename without extension.
    API_FUNCTION() String GetNewItemName() const;
    /// Set a text or binary source-record template. The record's Tag must match this registration.
    API_FUNCTION() bool SetDefaultSnapshot(const Array<byte>& snapshot);
    /// Get whether file creation has a template or callback.
    API_FUNCTION() bool CanCreate() const;
    /// Create a new .VoidAsset without overwriting an existing file. Callback output is checked against the registered Tag.
    API_FUNCTION() bool CreateFile(const String& path);
    /// Dispatch an existing matching file to its native editor callback. Returns false if no editor is bound.
    API_FUNCTION() bool OpenFile(const String& path);
    /// Ask the managed content browser to start creating/renaming this type in the current folder.
    API_FUNCTION() bool BeginCreate();
    /// Get the last registration or file-operation error.
    API_FUNCTION() String GetLastError() const;
    /// Optional native/custom creation callback; must write a matching source record before returning.
    API_EVENT() Delegate<const String&> CreateRequested;
    /// Native editor callback. It may show a native/dockable window through the window bridge.
    API_EVENT() Delegate<const String&> OpenRequested;
};

/// Managed content database boundary; data parsing and registered handlers stay native.
API_CLASS(Static, Namespace = "VoidScript") class VOIDSCRIPT_API VEEditorContentBridge
{
    DECLARE_SCRIPTING_TYPE_NO_SPAWN(VEEditorContentBridge);

public:
    /// Notify the adapter to refresh its content browser views.
    API_EVENT() static Delegate<> RegistrationsChanged;
    /// Ask the adapter to begin a create/rename operation for a registered type.
    API_EVENT() static Delegate<int32> CreateItemRequested;
    /// Attach/detach the managed editor adapter without destroying native registrations.
    API_FUNCTION() static void SetHostAvailable(bool available);
    /// Check whether an editor adapter is attached.
    API_FUNCTION() static bool IsHostAvailable();
    /// List current native registrations.
    API_FUNCTION() static Array<VEContentFileProxy*> GetRegistrations();
    /// Resolve a current registration by identifier; stale identifiers return null.
    API_FUNCTION() static VEContentFileProxy* Find(int32 handle);
    /// Resolve a current registration by its exact saved Tag.
    API_FUNCTION() static VEContentFileProxy* FindType(const String& typeTag);
    /// Read a text or binary record's Tag. Invalid records return an empty string.
    API_FUNCTION() static String GetFileTypeTag(const String& path);
};
#include "VEContentFileProxy.h"
#include "../../Core/Runtime/ReflectionServices.h"
#include "Engine/Platform/File.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Threading/Threading.h"
#include <limits.h>
namespace
{
    Array<VEContentFileProxy*> Registrations;
    int32 NextHandle = 0;
    bool HostAvailable = false;
    String RecordTag(const void* bytes, int32 count)
    {
        using R = VoidScriptRuntime::ReflectionServices;
        void* record = R::ParseRecord(const_cast<void*>(bytes), uint64(count));
        if (!record)
            return String::Empty;
        void* text = R::ReadTextField(record, const_cast<char*>("Tag"));
        R::DestroyRecord(record);
        String result;
        const auto length = R::TextLength(text);
        if (text && length <= INT_MAX)
            result = String(StringAnsi(static_cast<const char*>(R::TextData(text)), int32(length)));
        R::ReleaseText(text);
        return result;
    }
    bool ValidName(const String& name)
    {
        if (name.IsEmpty() || name == TEXT(".") || name == TEXT("..") || name.EndsWith('.') || name.EndsWith(' '))
            return false;
        for (int32 n = 0; n < name.Length(); ++n)
        {
            const Char c = name[n];
            if (c < 32 || c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' ||
                c == '?' || c == '*')
                return false;
        }
        return true;
    }
    bool AssetPath(const String& path)
    {
        return path.EndsWith(TEXT(".voidasset"), StringSearchCase::IgnoreCase);
    }
    void Changed()
    {
        if (HostAvailable)
            VEEditorContentBridge::RegistrationsChanged();
    }
} // namespace
Delegate<> VEEditorContentBridge::RegistrationsChanged;
Delegate<int32> VEEditorContentBridge::CreateItemRequested;
VEContentFileProxy::VEContentFileProxy(const SpawnParams& params) : ScriptingObject(params) {}
VEContentFileProxy::~VEContentFileProxy()
{
    Unregister();
}
bool VEContentFileProxy::Register(const String& typeTag, const String& displayName, const String& newItemName)
{
    _lastError = String::Empty;
    if (!IsInMainThread())
    {
        _lastError = TEXT("Register content types on the editor thread.");
        return false;
    }
    if (_handle)
    {
        _lastError = TEXT("This proxy is already registered. Unregister it before changing its type.");
        return false;
    }
    if (typeTag.IsEmpty() || displayName.IsEmpty() || !ValidName(newItemName))
    {
        _lastError = TEXT("Provide a nonempty type Tag and display name, and a valid default filename.");
        return false;
    }
    if (VEEditorContentBridge::FindType(typeTag))
    {
        _lastError = TEXT("A content proxy is already registered for this Tag.");
        return false;
    }
    if (NextHandle == INT_MAX)
    {
        _lastError = TEXT("Content registration identifiers are exhausted.");
        return false;
    }
    _typeTag = typeTag;
    _displayName = displayName;
    _newItemName = newItemName;
    _defaultSnapshot.Clear();
    _handle = ++NextHandle;
    Registrations.Add(this);
    Changed();
    return true;
}
void VEContentFileProxy::Unregister()
{
    if (!_handle)
        return;
    for (int32 n = 0; n < Registrations.Count(); ++n)
        if (Registrations[n] == this)
        {
            Registrations.RemoveAt(n);
            break;
        }
    _handle = 0;
    Changed();
}
bool VEContentFileProxy::SetDefaultSnapshot(const Array<byte>& snapshot)
{
    _lastError = String::Empty;
    if (!_handle)
    {
        _lastError = TEXT("Register the content type before setting its template.");
        return false;
    }
    if (snapshot.HasItems() && RecordTag(snapshot.Get(), snapshot.Count()) != _typeTag)
    {
        _lastError = TEXT("The default snapshot is invalid or has a different Tag.");
        return false;
    }
    _defaultSnapshot = snapshot;
    return true;
}
bool VEContentFileProxy::CanCreate() const
{
    return _handle && (_defaultSnapshot.HasItems() || CreateRequested.IsBinded());
}
bool VEContentFileProxy::CreateFile(const String& path)
{
    _lastError = String::Empty;
    if (!CanCreate())
    {
        _lastError = TEXT("This type has no registered creation callback or snapshot template.");
        return false;
    }
    if (!AssetPath(path))
    {
        _lastError = TEXT("Source-record content uses .VoidAsset.");
        return false;
    }
    if (FileSystem::FileExists(path))
    {
        _lastError = TEXT("The content file already exists; creation will not overwrite it.");
        return false;
    }
    if (CreateRequested.IsBinded())
        CreateRequested(path);
    else
    {
        auto* file = File::Open(path, FileMode::CreateNew, FileAccess::Write, FileShare::None);
        if (!file)
        {
            _lastError = TEXT("Cannot create a new content file.");
            return false;
        }
        uint32 written = 0;
        const bool failed = file->Write(_defaultSnapshot.Get(), uint32(_defaultSnapshot.Count()), &written);
        file->Close();
        Delete(file);
        if (failed || written != uint32(_defaultSnapshot.Count()))
        {
            _lastError = TEXT("Cannot write the complete content snapshot.");
            return false;
        }
    }
    if (VEEditorContentBridge::GetFileTypeTag(path) != _typeTag)
    {
        _lastError = TEXT("Creation did not produce a readable snapshot with the registered Tag.");
        return false;
    }
    return true;
}
bool VEContentFileProxy::OpenFile(const String& path)
{
    _lastError = String::Empty;
    if (!_handle || !AssetPath(path) || VEEditorContentBridge::GetFileTypeTag(path) != _typeTag)
    {
        _lastError = TEXT("The file does not match this live content registration.");
        return false;
    }
    if (!OpenRequested.IsBinded())
    {
        _lastError = TEXT("No editor callback is bound for this content type.");
        return false;
    }
    OpenRequested(path);
    return true;
}
bool VEContentFileProxy::BeginCreate()
{
    if (!HostAvailable || !CanCreate() || !VEEditorContentBridge::CreateItemRequested.IsBinded())
    {
        _lastError = TEXT("The content browser is unavailable or this type cannot create files.");
        return false;
    }
    VEEditorContentBridge::CreateItemRequested(_handle);
    return true;
}
void VEEditorContentBridge::SetHostAvailable(bool available)
{
    HostAvailable = available;
}
bool VEEditorContentBridge::IsHostAvailable()
{
    return HostAvailable;
}
Array<VEContentFileProxy*> VEEditorContentBridge::GetRegistrations()
{
    return Registrations;
}
VEContentFileProxy* VEEditorContentBridge::Find(int32 handle)
{
    for (auto* proxy : Registrations)
        if (proxy->GetHandle() == handle)
            return proxy;
    return nullptr;
}
VEContentFileProxy* VEEditorContentBridge::FindType(const String& tag)
{
    for (auto* proxy : Registrations)
        if (proxy->GetTypeTag() == tag)
            return proxy;
    return nullptr;
}
String VEEditorContentBridge::GetFileTypeTag(const String& path)
{
    Array<byte> bytes;
    if (!AssetPath(path) || File::ReadAllBytes(path, bytes) || bytes.IsEmpty())
        return String::Empty;
    return RecordTag(bytes.Get(), bytes.Count());
}
bool VEContentFileProxy::IsRegistered() const
{
    return _handle != 0;
}
int32 VEContentFileProxy::GetHandle() const
{
    return _handle;
}
String VEContentFileProxy::GetTypeTag() const
{
    return _typeTag;
}
String VEContentFileProxy::GetDisplayName() const
{
    return _displayName;
}
String VEContentFileProxy::GetNewItemName() const
{
    return _newItemName;
}
String VEContentFileProxy::GetLastError() const
{
    return _lastError;
}
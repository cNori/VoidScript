#if !USE_EDITOR
// Shipping host: linked C++ only. No compiler, file watcher or replacement job.
#include "VEInterpreter.h"
#include "../Core/Runtime/CookedProgram.h"
#include "Engine/Engine/Time.h"
#include "Engine/Core/Log.h"
#include "Engine/Threading/Threading.h"
#include <string.h>
using namespace VoidScriptRuntime;
struct VEInterpreter::Runtime
{
    const CookedProgram* Program = nullptr;
    void* Context = nullptr;
    bool Running = false, HasExitCode = false;
    int32 ExitCode = 0;
    Array<VEFunctionExecution> Counters;
    ~Runtime()
    {
        if (Context)
            Program->Module->Release(Context);
    }
    const CookedEntry* Find(const String& requested) const
    {
        String name = requested, owner;
        const int32 dot = name.FindLast('.');
        if (dot >= 0)
        {
            owner = name.Substring(0, dot);
            name = name.Substring(dot + 1);
        }
        if (owner.HasChars() && owner != String(Program->Owner))
            return nullptr;
        for (size_t n = 0; n < Program->EntryCount; ++n)
            if (name == String(Program->Entries[n].Name))
                return Program->Entries + n;
        return nullptr;
    }
    bool Run(const CookedEntry* entry, void* value = nullptr)
    {
        if (!entry)
            return false;
        void* args[] = {value};
        const bool ok = Program->Module->Invoke(Context,
                                                Program->Owner,
                                                entry->Name,
                                                entry->Input == CookedEntry::Argument::None ? nullptr : args,
                                                entry->Input == CookedEntry::Argument::None ? 0 : 1);
        for (auto& counter : Counters)
            if (counter.Name == String(entry->Name))
            {
                ++counter.NativeCalls;
                if (!ok)
                    ++counter.FailedNativeCalls;
                break;
            }
        return ok;
    }
};
VEInterpreter::VEInterpreter(const SpawnParams& params) : Script(params) {}
VEInterpreter::~VEInterpreter()
{
    OnDisable();
}
bool VEInterpreter::IsRunningLocked() const
{
    return _runtime && _runtime->Running;
}
bool VEInterpreter::HasEntryLocked(const char* name) const
{
    return IsRunningLocked() && _runtime->Find(String(name));
}
uint32 VEInterpreter::CountCallSitesLocked(const char*, const char*) const
{
    return 0;
}
bool VEInterpreter::ExecuteLocked(const String& name, float* value)
{
    if (!IsRunningLocked())
        return false;
    const auto* entry = _runtime->Find(name);
    const auto expected = value ? CookedEntry::Argument::Float : CookedEntry::Argument::None;
    if (!entry || entry->Input != expected)
    {
        _lastError = TEXT("No compiled entry with this signature: ") + name;
        return false;
    }
    const bool ok = _runtime->Run(entry, value);
    if (!ok)
        _lastError = TEXT("Compiled VoidScript entry failed: ") + name;
    return ok;
}
void VEInterpreter::OnEnable()
{
    ScopeLock lock(_mutex);
    if (IsRunningLocked())
        return;
    size_t count = 0;
    const auto* programs = GetCookedPrograms(count);
    const CookedProgram* selected = nullptr;
    for (size_t n = 0; n < count; ++n)
    {
        bool match = GraphName.HasChars() ? GraphName == String(programs[n].Owner) : false;
        if (GraphName.IsEmpty())
            for (size_t e = 0; e < programs[n].EntryCount; ++e)
                if (!strcmp(programs[n].Entries[e].Name, "main") &&
                    programs[n].Entries[e].Input == CookedEntry::Argument::Status)
                    match = true;
        if (match)
        {
            if (selected)
            {
                _lastError = TEXT("Multiple compiled owners match; set GraphName explicitly.");
                return;
            }
            selected = programs + n;
        }
    }
    if (!selected || !VE_NativeModule::Valid(selected->Module))
    {
        _lastError = TEXT("No linked VoidScript program found. Set GraphName and cook the project again.");
        LOG(Error, "{0}", _lastError);
        return;
    }
    delete _runtime;
    _runtime = new Runtime;
    _runtime->Program = selected;
    _runtime->Context = selected->Module->Create();
    if (!_runtime->Context)
    {
        _lastError = TEXT("Cannot construct compiled VoidScript context.");
        delete _runtime;
        _runtime = nullptr;
        return;
    }
    for (size_t n = 0; n < selected->EntryCount; ++n)
    {
        VEFunctionExecution counter;
        counter.Owner = String(selected->Owner);
        counter.Name = String(selected->Entries[n].Name);
        counter.NativeReady = true;
        _runtime->Counters.Add(counter);
    }
    _runtime->Running = true;
    const auto* start = _runtime->Find(selected->IsGraph ? TEXT("Make") : TEXT("main"));
    if (start)
    {
        const bool status = start->Input == CookedEntry::Argument::Status;
        if ((!status && start->Input != CookedEntry::Argument::None) ||
            !_runtime->Run(start, status ? &_runtime->ExitCode : nullptr))
        {
            _lastError = TEXT("Compiled VoidScript initialization failed.");
            _runtime->Running = false;
        }
        else
            _runtime->HasExitCode = status;
    }
}
void VEInterpreter::OnDisable()
{
    ScopeLock lock(_mutex);
    if (IsRunningLocked())
    {
        const auto* end = _runtime->Find(TEXT("Destroy"));
        if (end && end->Input == CookedEntry::Argument::None)
            _runtime->Run(end);
        _runtime->Running = false;
    }
    delete _runtime;
    _runtime = nullptr;
}
void VEInterpreter::OnDestroy()
{
    OnDisable();
}
void VEInterpreter::OnUpdate()
{
    ScopeLock lock(_mutex);
    if (!IsRunningLocked())
        return;
    const auto* tick = _runtime->Find(TEXT("Tick"));
    if (tick && tick->Input == CookedEntry::Argument::Float)
    {
        float delta = Time::GetDeltaTime();
        ExecuteLocked(TEXT("Tick"), &delta);
    }
}
bool VEInterpreter::Execute(const String& name)
{
    ScopeLock lock(_mutex);
    return ExecuteLocked(name);
}
bool VEInterpreter::ExecuteFloat(const String& name, float value)
{
    ScopeLock lock(_mutex);
    return ExecuteLocked(name, &value);
}
bool VEInterpreter::ExecuteText(const String&, const String&)
{
    ScopeLock lock(_mutex);
    _lastError = TEXT(
        "Cooked ExecuteText requires an explicit native text binding; pointer IO never accepts a guessed string layout.");
    return false;
}
Array<String> VEInterpreter::GetExecutableFunctions() const
{
    ScopeLock lock(_mutex);
    Array<String> names;
    if (_runtime)
        for (size_t n = 0; n < _runtime->Program->EntryCount; ++n)
            if (_runtime->Program->Entries[n].Input == CookedEntry::Argument::None)
                names.Add(String(_runtime->Program->Owner) + TEXT(".") + String(_runtime->Program->Entries[n].Name));
    return names;
}
uint32 VEInterpreter::GetRevision() const
{
    ScopeLock lock(_mutex);
    return _runtime ? 1 : 0;
}
bool VEInterpreter::GetIsCompiling() const
{
    return false;
}
bool VEInterpreter::GetRunning() const
{
    ScopeLock lock(_mutex);
    return IsRunningLocked();
}
bool VEInterpreter::GetUsingNative() const
{
    return GetRunning();
}
Array<VEFunctionExecution> VEInterpreter::GetFunctionExecution() const
{
    ScopeLock lock(_mutex);
    return _runtime ? _runtime->Counters : Array<VEFunctionExecution>();
}
String VEInterpreter::GetCompilingFunction() const
{
    return String::Empty;
}
String VEInterpreter::GetNativeDiagnostic() const
{
    return String::Empty;
}
bool VEInterpreter::GetHasExitCode() const
{
    ScopeLock lock(_mutex);
    return _runtime && _runtime->HasExitCode;
}
int32 VEInterpreter::GetExitCode() const
{
    ScopeLock lock(_mutex);
    return _runtime ? _runtime->ExitCode : 0;
}
String VEInterpreter::GetLastError() const
{
    ScopeLock lock(_mutex);
    return _lastError;
}
void VEInterpreter::SubmitSourceText(const String&)
{
    _lastError = TEXT("Source/JIT compilation is editor-only. Use AutomationProgram for player VASM.");
}
void VEInterpreter::UpdateCompilation() {}
bool VEInterpreter::Compile()
{
    _lastError = TEXT("Final C++ is built by Flax cooking; runtime compilation is disabled.");
    return false;
}
bool VEInterpreter::CompileCpp(bool)
{
    return Compile();
}
bool VEInterpreter::PrepareNative()
{
    return GetRunning();
}
String VEInterpreter::GetCppSource(bool) const
{
    return String::Empty;
}
String VEInterpreter::GetSourceText() const
{
    return String::Empty;
}
String VEInterpreter::GetCompiledSource() const
{
    return String::Empty;
}
bool VEInterpreter::Reload()
{
    _lastError = TEXT("Hot reload is editor-only in cooked games.");
    return false;
}

#endif

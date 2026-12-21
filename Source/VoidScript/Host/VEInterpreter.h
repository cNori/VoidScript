#pragma once
#include "Engine/Scripting/Script.h"
#include "Engine/Platform/CriticalSection.h"
#include "Engine/Core/Collections/Array.h"

/// Per-function dispatch counters for the current source revision. Inlined calls
/// execute inside their native parent's unit and do not enter dispatch separately.
API_STRUCT(Namespace = "VoidScript") struct VOIDSCRIPT_API VEFunctionExecution
{
    DECLARE_SCRIPTING_TYPE_MINIMAL(VEFunctionExecution);
    /// Declaring graph or library.
    API_FIELD() String Owner;
    /// Callable name; overloaded functions have separate entries.
    API_FIELD() String Name;
    /// Invocations that actually entered the generated native module.
    API_FIELD() uint64 NativeCalls = 0;
    /// Entries routed to the instruction interpreter.
    API_FIELD() uint64 InterpreterEntries = 0;
    /// Native invocations that reported failure; never retried in the interpreter.
    API_FIELD() uint64 FailedNativeCalls = 0;
    /// Whether a matching native unit is currently loaded and callable.
    API_FIELD() bool NativeReady = false;
    /// Whether this native unit was reused from the previous source revision.
    API_FIELD() bool PreservedNative = false;
    /// Reason native compilation is unavailable or failed for this function.
    API_FIELD() String Diagnostic;
};

/// Hosts a marked VoidScript program entry, graph callbacks or a library module.
API_CLASS(Namespace = "VoidScript", Attributes = "FlaxEngine.Category(\"VoidScript\")")
class VOIDSCRIPT_API VEInterpreter : public Script
{
    API_AUTO_SERIALIZATION();
    DECLARE_SCRIPTING_TYPE(VEInterpreter);

private:
    struct SourceUnit
    {
        String Path;
        StringAnsi Text;
        bool operator==(const SourceUnit& other) const
        {
            return Path == other.Path && Text == other.Text;
        }
    };
    using SourceUnits = Array<SourceUnit>;
    struct Runtime;
    struct LiveUpdate;
    LiveUpdate* _live = nullptr;
    Runtime* _runtime = nullptr;
    bool _waitingForProject = false;
    String _lastError;
    String _compiledSource;
    String _cppSource, _cppFullSource;
    String ResolveSourcePath() const;
    void UpdateSource();
    void InstallReadyReplacementLocked();
    void StopCompiler();
    void UpdateNativeCompilation();
    void LibraryState(String& key, int64& stamp, uint64& size) const;
    bool ReadLibraries(StringAnsi& text, SourceUnits& application, String& error) const;
    bool Install(Runtime* replacement, bool preserveState);

protected:
    CriticalSection _mutex;
    // Host event adapters hold this lock across their own native context and
    // the complete invocation. These helpers never acquire the lock again.
    bool ExecuteLocked(const String& name, float* value = nullptr);
    bool IsRunningLocked() const;
    bool HasEntryLocked(const char* name) const;
    uint32 CountCallSitesLocked(const char* entry, const char* prefix) const;

public:
    ~VEInterpreter() override;
    /// Optional entry file relative to the project; empty compiles the configured source folders.
    API_FIELD() String SourcePath;
    /// Optional extra standard library override; file dependencies use #include and SourceFolders as search roots.
    API_FIELD() String StandardLibraryPath;
    /// Optional application library composed alongside the standard library. Watched for saved edits.
    API_FIELD() String ApplicationLibraryPath;
    /// Optional graph or library owner for lifecycle callbacks. A selected library may provide main(out int errorcode).
    API_FIELD() String GraphName = TEXT("");
    /// Watch saved source changes while running.
    API_FIELD() bool AutoReload = true;
    /// Quiet time after the last edit before compiling a replacement, in seconds.
    API_FIELD() float ReloadDelay = 0.25f;
    /// Successfully installed program revisions.
    API_PROPERTY() uint32 GetRevision() const;
    /// Whether a replacement is compiling on a worker thread.
    API_PROPERTY() bool GetIsCompiling() const;
    /// Whether the current graph instance is running successfully.
    API_PROPERTY() bool GetRunning() const;
    /// Whether the running instance executes generated C++.
    API_PROPERTY() bool GetUsingNative() const;
    /// Actual dispatch counters, not just DLL readiness. Counters reset on a source swap.
    API_FUNCTION() Array<VEFunctionExecution> GetFunctionExecution() const;
    /// Function whose native unit is currently compiling, if any.
    API_PROPERTY() String GetCompilingFunction() const;
    /// Native compiler/loader diagnostics when the interpreter fallback is selected.
    API_PROPERTY() String GetNativeDiagnostic() const;
    /// Whether main has successfully returned an integer status.
    API_PROPERTY() bool GetHasExitCode() const;
    /// Last main output status; does not shut down the engine or replace VM diagnostics.
    API_PROPERTY() int32 GetExitCode() const;
    /// Last compilation, binding or execution error.
    API_PROPERTY() String GetLastError() const;
    /// Queue an unsaved editor buffer. Latest edits supersede older builds.
    API_FUNCTION() void SubmitSourceText(const String& source);
    /// Poll saved edits and process background compilation without running Tick. Also usable in edit mode.
    API_FUNCTION() void UpdateCompilation();
    /// Compile without running in edit mode; preserve compatible running state during play.
    API_FUNCTION() bool Compile();
    /// Generate native C++ without running it. Full mode removes functions outside runtime-root reachability.
    API_FUNCTION() bool CompileCpp(bool fullyOptimized = false);
    /// Check native readiness. JIT functions enter through the interpreter, then promote independently when optimized code is current.
    API_FUNCTION() bool PrepareNative();
    /// Generated C++ snapshot for the requested optimization mode.
    API_FUNCTION() String GetCppSource(bool fullyOptimized = false) const;
    /// Original source buffer, or the current source file when no buffer is queued.
    API_FUNCTION() String GetSourceText() const;
    /// Optimized VoidAssembly from the last successful compilation, not a reconstruction.
    API_FUNCTION() String GetCompiledSource() const;
    /// Reload and restart; a failed replacement leaves the prior instance intact.
    API_FUNCTION() bool Reload();
    /// Parameterless library nodes/ASM functions available for explicit host calls.
    API_FUNCTION() Array<String> GetExecutableFunctions() const;
    /// Invoke a qualified parameterless library node/ASM function, or a graph node on this instance.
    API_FUNCTION() bool Execute(const String& name);
    /// Invoke a named graph node with one input float.
    API_FUNCTION() bool ExecuteFloat(const String& name, float value);
    /// Invoke a node taking one input pointer containing a borrowed ReflectionServices text handle. Copy it to retain it.
    API_FUNCTION() bool ExecuteText(const String& name, const String& value);
    void OnEnable() override;
    void OnDisable() override;
    void OnDestroy() override;
    void OnUpdate() override;
};

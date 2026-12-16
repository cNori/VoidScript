# VoidScript project settings

`VoidScriptProject.VoidProject` lives beside the solution and contains ordinary
VoidScript source. The native tool runs the shared `Source` parser, obtains
`library VoidProjectInfo`, then reads its field declarations through the source
model. It never executes project code. JSON project descriptors are rejected.

```voidscript
library VoidProjectInfo
{
    // Void Engine spec
    const char[] Type = u8"FE_VES_HOST";
    const ulong Version = 0;
    const ulong Info = 0; // Library = 0, Executable = 1

    const char16[,] SourceFolders = [u"Content"];
    const char16[,] VEReflectSourceFolders;
    const char[] VEReflectGlobalNamespaceOverwrite = u8"FlaxEngine";
    const bool Enabled = true;
    const bool JustInTimeCompile = true;
    const bool PreferedCppCompile = true;
    const char16[] CppOutputFolder = u"Cache/VoidScript/Cpp";
    const char16[] ReflectOutputFolder = u"Source/VoidScript/Host/Generated";
    const char16[] VASMOutputFolder = u"Cache/VoidScript/VASM";
    const char16[] OutputCasheFolder = u"Cache/VoidScript";
    const char[,] Defines = ["WIN64": "1", "USE_EDITOR": "1"];
    const char[,] CompilerArguments = ["--target=x86_64-pc-windows-msvc"];
}
```

Only const fields of the specified primitive or primitive-array types are allowed.
Type, Version and Info require explicit constant initializers. Functions, mutable
fields, extra containers, unknown settings, duplicate names, nonliteral values,
unsupported versions and invalid project kinds are rejected. Uninitialized optional
fields retain empty/default values. `[,]` retains an omitted rectangular rank;
settings string tables are read from their parsed initializer elements, including
unequal-length strings. No runtime array allocation is needed to read settings.

Relative paths resolve from the project file's directory. `$(ProjectPath)` names
that directory. The native generator additionally supports these const fields:

| Field | Type | Purpose |
| --- | --- | --- |
| VEReflectEngineFolder | char16[] | Engine root; supplies `$(EnginePath)` |
| VEReflectModule | char[] | Native output module name |
| VEReflectSourceFiles | char16[,] | Explicit root headers |
| VEReflectIncludeFolders | char16[,] | Compiler include roots |
| VEReflectInstanceMethods | bool | Include instance method projection |
| VEReflectNativeClasses | char[,] | Native C++ class : source alias pairs |
| VEReflectLifetimePolicy | char[] | Native lifetime policy type |
| VEReflectLifetimeHeader | char16[] | Its header |
| VEReflectMetadataOnlyFields | char[,] | Qualified non-exported field patterns |

VEReflectSourceFolders recursively discovers .h/.hpp files; explicit source files
select smaller API surfaces. Include paths and compiler definitions come from the
descriptor, with no second hard-coded Flax profile in the executable.

```powershell
Tools/BuildVEReflect.cmd
Binaries/Tools/VE_Reflect.exe bind --print-settings
Binaries/Tools/VE_Reflect.exe bind
# Select another descriptor explicitly:
Binaries/Tools/VE_Reflect.exe bind --project path/Project.VoidProject
```

With no input headers, the tool finds the nearest `.VoidProject` from the working
directory, then the executable's directory. Ambiguous choices require `--project`.
No arguments also generates the default project. `host-bindings` is an alias for
this project-based path. `--engine` can override VEReflectEngineFolder for one run;
`--target` is no longer used. Explicit header commands remain standalone.

`--print-settings` uses JSON only as diagnostic output. Reflection metadata and
LLMLink use JSON as interchange data; the saved project is VoidScript.
All descriptor fields are exposed to source tools. Interpreter/JIT and compiler
output preferences are configuration data; this loader does not implement a JIT.

See [shared C++/C#/RPC source tools](Source/VoidScript/Core/Text/SourceModel.md).
## Flax editor startup

The editor loads `Path.Combine(Globals.ProjectFolder,
Editor.GameProject.Name + "Project.VoidProject")` during plugin initialization.
For FDOS this is `D:/FlaxProjects/FDOS/FDOSProject.VoidProject`.
If absent, the shared source builder creates `library VoidProjectInfo`, then the
reflection API fills the default const initializers. A complete temporary file is
published without replacing an existing descriptor. Existing source is parsed and
validated; invalid files are reported without rewriting them.

`VoidScript.Editor.VoidScriptProject.Document`, `.Library` and `.FilePath` expose
the loaded source and reflection handles. The editor releases the document during
plugin shutdown. New configurations include Content and the plugin's standard
library folders, enabled interpreter/JIT preferences, cache output folders, and
empty reflection roots/defines/compiler arguments for project-specific setup.
## Interpreter and compiler consumers

Successful startup loading publishes an immutable native settings snapshot.
`VoidScriptProject.Apply()` publishes reflected edits; failed validation retains
the previous snapshot. Each background compilation captures one revision, and a
result compiled against superseded settings is not installed.

- SourceFolders: recursively discovers .VoidScript files, with deterministic
  ordering and overlapping-folder deduplication. Library changes participate in
  the existing live-update poll. Empty interpreter SourcePath compiles the whole
  project; a nonempty SourcePath selects an entry source. StandardLibraryPath and
  ApplicationLibraryPath remain optional explicit overrides, without default paths.
- Enabled: controls interpreter execution. When false, saved edits generate C++
  output only; no VM storage, lifecycle nodes, script calls or runtime native DLL
  loading are performed. The two settings below do not affect this code-only mode.
  Flax can handle C++ hot reload if CppOutputFolder is part of its watched build
  sources; this mode does not force an engine build or relocate generated files.
- JustInTimeCompile: when the interpreter is enabled, saved edits compile on a
  background job and install runnable interpreter code before a cold C++ build.
  When false, compile explicitly first; source edits do not start live jobs.
- PreferedCppCompile: prefer matching cached native code when available. With JIT
  enabled, cold native builds run in the background while the interpreter runs.
  Finished builds replace the VM only when live state can transfer safely; managed
  state may require Reload to use the newly cached module. Generation/compiler/
  linker/loader failures keep interpreter execution. UsingNative reports the
  selected backend; NativeDiagnostic explains pending builds and fallback.
- CppOutputFolder: emitted .cpp and .cpp.rsp build inputs.
- VASMOutputFolder: typed .VoidScriptAssembly snapshots.
- OutputCasheFolder: compile-input manifests with settings and source stamps/hashes.
- ReflectOutputFolder: native reflection generator output (VE_Reflect bind).
- Defines: emitted C++ macro preamble and response-file -D arguments.
- CompilerArguments: preserved as individual native response-file arguments, with
  project/engine path variables expanded by the host. Arguments are not VASM ops.
- Info: native C++ executable mode may emit an OS main; library mode does not.

All configured relative paths resolve from the descriptor directory. Empty output
fields disable that artifact category. Native execution requires CppOutputFolder
and OutputCasheFolder. CompileCpp remains an explicit source-preview action;
Compile, Reload and live compilation use PreferedCppCompile for execution.

The standalone source compiler also accepts the descriptor:

```powershell
Tools/BuildUICodegen.cmd
Cache/UICompiler/UICodegen.exe --project path/Project.VoidProject
Cache/UICompiler/UICodegen.exe --project path/Project.VoidProject --full
```

This explicit compile command uses the selected project's source folders and
output paths independently of the editor. Its native compilation inputs are
covered by Tests/ProjectCompiler/Run.cmd, including generated C++ execution.
## Native execution settings

The Windows host uses a clang++ driver targeting the MSVC ABI. It discovers the
Visual Studio LLVM installation or LLVM; `VOID_SCRIPT_CPP_COMPILER` can select
another installed clang++. These optional const fields provide project overrides:

| Field | Type | Purpose |
| --- | --- | --- |
| CppCompiler | char16[] | Path to clang++ |
| CppIncludeFolders | char16[,] | Additional include directories |
| CppLibraries | char16[,] | Additional native import/static library paths |
| CppLinkArguments | char[,] | Additional driver/link arguments |

Defines and CompilerArguments are applied to the actual compiler invocation.
Relative paths and `$(ProjectPath)` / `$(EnginePath)` use the loaded descriptor.
The host adds its ABI definitions, SDK/engine includes and available host import
libraries. CompilerArguments must be compatible with that host ABI.

`OutputCasheFolder/Native/<hash>` contains module.cpp, module.rsp, compiler.log,
dependency information and the compiled DLL. Cache validity includes generated
source, options, compiler/link libraries and included-header contents. Each running
interpreter loads a separate DLL copy, so library globals are isolated. Replacing
an instance unloads its copy; the reusable compiled DLL remains cached.

Compatible scalar state can survive native replacement and native/interpreter
switches. Native-to-native replacement also supports compatible plain value
layouts. Managed graph/Wildcard state, pointers or incompatible layouts keep the
previous native instance alive and require explicit Reload to restart. Native
invocation errors stop execution; they do not retry an already-started call in the
interpreter. Unsupported hosts use interpreter fallback.

`Tests/NativeModule/Run.cmd` tests generated modules independently. `RunHost.ps1`
launches an opt-in headless Flax test covering native execution, isolated instances,
cache reuse, scalar state transfer, compiler failure and missing-export fallback.
It accepts `-Editor` and `-Project` paths and closes its own child process.
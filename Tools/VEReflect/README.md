# Native VE_Reflect tool

`VE_Reflect` is a standalone C++14 executable that calls libclang's C API directly.
Generation does not invoke Python, a managed runtime, or a compiler subprocess.
The resulting application/runtime modules do not depend on libclang either.
The tool uses the existing private utility string/array implementation, not std
containers. Only the libclang shared library is loaded dynamically.

Build from the plugin root:

```powershell
Tools/BuildVEReflect.cmd
```

The executable is `Binaries/Tools/VE_Reflect.exe`. Visual Studio's x64 libclang is
found automatically. `--libclang PATH` or `VE_REFLECT_LIBCLANG` can select another
installation. On POSIX, `sh Tools/BuildVEReflect.sh` builds the same source with
`c++`; that platform build is provided but has not been exercised on this Windows
machine. The standalone CMake project under `Source/VE_Reflect` also provides a
`VE_ReflectTool` target. No LLVM C++ ABI or libclang import library is required.

```powershell
# Metadata and typed raw native bridges.
Binaries/Tools/VE_Reflect.exe reflect MyTypes.h --module MyTypes --output Generated -- -IMyIncludes -DMY_BUILD=1

# Also generate readonly VoidScript declarations and the embedded source export.
Binaries/Tools/VE_Reflect.exe bind MyAPI.h MyTypes.h --module MyAPI --output Generated --cpp-global-default-namespace MyEngine --instance-methods -- -IMyIncludes

# Compiler-resolved class templates and native graph blueprint bases.
Binaries/Tools/VE_Reflect.exe bind MyAPI.h --module MyAPI --output Generated --instance-methods --instantiate "Signal<int>" --native-class NativeWindow=Window

# Regenerate the current Flax host profile explicitly.
Binaries/Tools/VE_Reflect.exe bind

# Read the existing named generation settings without a Python loader.
Binaries/Tools/VE_Reflect.exe bind --print-settings
```

`bind` with no headers, no-argument invocation, and the compatibility alias
`host-bindings` read the discovered `.VoidProject` source descriptor. The shared
VoidScript parser reads `library VoidProjectInfo` and its const fields; there is no
hard-coded Flax generation profile or JSON project loader. Explicit `--project`
selects another descriptor. [Project schema and fields](../../VoidProject.md).
Explicit-header `bind`/`reflect` commands remain available for standalone libraries.
Compiler flags must match the consuming C++ build.

The tool retains private/protected fields as layout metadata, with no illegal
accessors; emits exact typed free/member-function handles; handles cv/ref returns,
bit fields and public MI/virtual-base casts; asks Clang about accessible implicit
lifecycle operations; and uses compiler witnesses for concrete template methods.
Unsupported operations keep explicit reasons in metadata/reports. No imaginary
call targets or runtime adapters are added to the language.

`--lifetime-policy QualifiedName --lifetime-header Header.h` selects the native
allocation/deletion/observation policy. Without a policy, C++14 over-aligned types
keep their metadata and placement invocation, but allocation factories require
aligned-new support from the consuming C++ standard. `--metadata-only-field PATTERN`
retains a field without address/read/write bridges when its symbol is not exported.
The Flax profile uses this for `CreateWindowSettings::TypeInitializer`.

Additional actions:

- `project Module.reflect.json --output Generated`: project existing metadata.
- `emit Module.reflect.json --output Generated --metadata-only`: emit independent
  inspection descriptors with no native invokers, accessors or allocation/deletion.
- `--registrations Name`: emit `Name.bindings.h/.cpp` registrations for ordinary
  functions. `--registration-namespace` and `--registration-api` configure the C++
  wrapper. Construction/destruction remain explicit host lifetime operations.
- `--include PATTERN`: narrow root-header selection; never widen into dependencies.
- `--include-root PATH`: supply a compiler include root and emit portable includes.

Cache keys cover the native tool binary, compiler version, target/flags, roots,
projection/lifetime settings and include environment. Transitive headers and
response files are content checked; modified/missing outputs invalidate the cache.
`--force` bypasses reuse. Native diagnostics are reported with a nonzero exit code.
Generated metadata/report JSON is an interchange/cache format, not a script save file.

Verification entry points contain no Python generation commands:

- `Tests/NativeReflect/Run.cmd`: real layout and bridge execution with ASan.
- `Tests/NativeReflect/CacheTest.ps1`: cache behavior, failed-scan preservation,
  compiler/dependency invalidation and Unicode/spaced paths.
- `Tests/DelegateProjection/Run.cmd`: concrete template/pack discovery and native
  blueprint execution through interpreter and generated C++.
- `Tests/NativeClassInheritance/Run.cmd`: reflected native constructors, copying,
  base calls, deletion observation and generated C++ subclasses.
- `Tests/WindowProjection/CheckHostBindings.cmd ENGINE_ROOT`: actual Flax headers.

Historical Python generators are kept only under `Tests/Reference/Legacy/PythonReflect`.
There is no automatic generator invocation in the Flax module build.
Project source folders, output directories and compile preferences now come from the loaded VoidProjectInfo. See [project consumers](../../../VoidProject.md#interpreter-and-compiler-consumers). SourcePath selects an optional entry file; StandardLibraryPath and ApplicationLibraryPath are explicit overrides.

# Runtime hosts

Add the native `VoidScript.VEInterpreter` script to an actor to run a graph without
a rendering surface. Its defaults discover source files from VoidProjectInfo.SourceFolders with no selected
application. Select `Content/Examples/HL-Tetris.VoidScript` for the maintained
headless example; its marked Entry library is selected automatically.
`SourcePath` is project-relative or absolute; `StandardLibraryPath` is an optional additional library override.

The interpreter inspector provides **Compile**, **Show Source**, and
**Show Compiled Source**. Compile validates/binds the current source without
executing main/Tick/Destroy in edit mode. During play it installs a successful
replacement while preserving compatible state. A failed compile leaves the
running instance and last successful assembly intact. Show Source displays the
submitted unsaved buffer, if any, otherwise the current file. Show Compiled Source
shows the optimized, typed VoidAssembly snapshot produced by the same lowering
pipeline used for execution; it compiles first when no snapshot exists. Both
previews are read-only, selectable floating windows. Reopen them after recompiling
to view a fresh snapshot.

C++ generation is separate from VM installation:

- **Compile C++ / Show C++ Source** optimizes function bodies and retains every
  concrete source function. Native events stay direct calls to their reflected
  C++ declarations; generic definitions remain compile-time templates.
- **Compile C++ Fully / Show Fully Optimized C++** retains the marked program
  entry, exported functions, explicitly selected caller roots and their
  dependencies. If a library supplies no exports or caller roots, its concrete
  callable API is retained. Exported functions remain native callable symbols;
  retained internal helpers can be inlined.
- Both generate C++ text without starting or changing the running VM. They do
  not build/load a native replacement DLL. Failed generation leaves the last
  successful C++ snapshot intact and reports LastError.

Generated scalar functions need only C/C++ runtime headers, with no std namespace
or containers. Graph-valued parameters use the core GraphLifetime shared-reference
wrapper, so add Source/VoidScript to the native include path. Native calls include
the headers identified by reflection. Native records use explicit construction
and destruction rather than requiring a nonexistent default constructor.

The current backend supports typed scalar storage, graph data/graph-reference
parameters, fixed native records, direct reflected free/static/constructor calls,
arithmetic, comparisons, casts/recasts, local jumps, expanded links and exec
callbacks. Unsupported dynamic/multidimensional array and enum value layouts, half values, general Wildcard
payloads, async/GPU nodes, native instance methods and pending nearest/select forms report an error rather than emitting guessed behavior. High-level callbacks and macros now bind through the same lowering pipeline.
The HL-Tetris graph bodies use supported callback lowering, but its external
TetrisBuffer array contract now requires redesign before the full file can compile. The interpreter host owns fixed,
one-dimensional scalar arrays (including board, bag and readonly lookup tables).
Array fields are zero-initialized; literal initializers populate their elements,
with omitted tail elements left zero. Dynamic, multidimensional and aggregate
element arrays currently report an explicit host error.

Program startup is explicit; graph callbacks remain optional:

| Source node | Host dispatch |
|---|---|
| Marked global-library `main(out int errorcode)` | Once after initial load or explicit Reload |
| `Tick()` or `Tick(in float deltaTime)` | Each enabled engine update |
| `Destroy()` | Before disable/teardown or an explicit restart |

`Execute(name)` invokes a parameterless node on the existing graph instance.
`ExecuteFloat(name,value)` invokes a node taking one input float. Overloads are
selected by that signature; an absent or mismatched entry reports `LastError`.
The actor API does not currently marshal arbitrary parameter/output lists.
The lower-level standalone `VoidScriptRuntime::Interpreter` retains its raw
typed-storage invocation interface.

Saved source/library edits compile on a worker and install between complete
invocations. `SubmitSourceText` queues an unsaved source buffer. A successful
compatible live replacement preserves mutable scalar, fixed-array and Wildcard fields and refreshes source
constants; it does not rerun `main`. An invalid replacement leaves the prior
instance running. `Reload` restarts. `Running`, `IsCompiling`, `Revision` and
`LastError` expose the current status.

`VoidScriptScreenScript` derives from `VEInterpreter` and adds the Render2D
`Draw()` event. Its neutral default is the standard library, with no selected application. Source loading,
execution and live updates are shared with the generic component; the base has
no render-task registration and does not require `Draw`.

Both hosts use `EngineBindings`, the shared compiler-generated native catalogue.
Its current configured roots are Render2D, Rectangle and Color; renaming the
facade does not add unsupported native APIs. Runtime loading still reports
unresolved native signatures. Complete Flax.Build catalogue integration remains
separate work.

Current actor-host state storage supports scalar and unset Wildcard fields.
Wildcard values preserve ownership across live replacement, and graph teardown
automatically destroys its Wildcard fields after the script Destroy body. Source
Wildcard initializers and general payload dispatch still need typed construction
support; the readonly standard-library IsValid query is supported now.
Aggregate graph
fields and automatic async scheduling
remain unsupported here and are reported rather than silently substituted. The
high-level Tetris source therefore remains a source/compiler example.

Validation: `Tests/RunInstructionValidationTests.cmd` executes the actual generic
demo in raw and optimized C++ interpreters, including independent state, Tick,
Reset and AddTime, without any Draw node or renderer context. The FDOS editor
target build verifies the native actor and generated C# bindings. This native
core test does not substitute for an interactive scene/render test.

External event declarations remain function-pointer signatures in the lowered
module's Events table. They never enter its executable Functions table.
Internal callable signatures can specialize fixed extents; C++ external
signatures cannot contain arrays, symbolic extents, exec or Wildcard types.
`[External("C++")]` selects a native binding; an unannotated event must receive
its callable target from the host.
Source control flow is compiled from declared pins and ASM, not from hardcoded
Branch/Sequence/For node names. Exec array sizes are captured from callback
elements; the ASM #for/#coppy/#end preprocessor runs before binding continuations
and optimization. Linked output bodies return to their specific continuation;
terminal jumps and source returns do not fall through sibling scopes. Macro
entries share their placement's data storage, while secondary entries such as
Break return to the triggering continuation. Scoped locals initialize when their
scope executes. Recursive source expansion is rejected.

Named pure data nodes are emitted where consumed, so loop conditions are reevaluated after their dependencies change. Make declarations retain mutable placement storage instead of constructing a new value at every read.

C++ externals must declare concrete, non-array parameter types. All arrays
(`T[]`, `T[Count]`, and `T[200]`), explicit `exec`, generic categories and all
Wildcard parameters are rejected before specialization and native binding.
These restrictions also apply to unused external declarations in a compiled
module; internal VoidScript templates and unannotated event pointers retain
their existing rules. No native template instantiation or array conversion is inferred.
The HL-Tetris TetrisBuffer API still uses external array declarations and is
intentionally rejected pending a supported implementation/boundary design.

`MemoryAddress` is a distinct, non-owning builtin mapped to `void*` in generated
C++ and pointer-width storage in the interpreter. It is not a numeric type or an
enum underlying type. `null` is its zero-address literal. Copying an address
never copies, retains or frees its pointee. Pointer equality/inequality are
supported; numeric arithmetic and implicit integer conversions are rejected.
An explicit equal-width `rcast` remains a bit reinterpretation.
The interpreter's existing `new`, `fill`, `copy` and `free` instructions accept
pointer-tagged registers; addresses can now be loaded/stored through declared
MemoryAddress parameters and fields. Both interpreter and C++ output implement the typed memory operations described
in Core/ASM/Specification.md.
Explicit native bindings match MemoryAddress to `void*` and input `const void*`.
Const-pointee returns or pointer references that would lose pointee constness,
typed pointers, and pointer-to-pointer signatures are not guessed into this type.
Automatic projection of arbitrary pointer APIs remains disabled; declare the
explicit external signature. MemoryAddress itself has no implicit lifetime checks.

## Program entry and library modules

```cpp
[ProgramEnttry]
library Entry : global
{
    node main(out int errorcode)
    {
        int.Assign(errorcode, 0);
    }
}
```

The exact marker is `[ProgramEnttry]`. It selects the entry automatically,
independently of the fallback GraphName. Exactly one marked global library and
one concrete node/asm main with one writable output int are allowed. Main may
not be pure, const, async, GPU-qualified, overloaded, an event or a macro.
Compile reports missing/malformed marked entries instead of falling back.

The interpreter invokes main synchronously and exposes HasExitCode and ExitCode
only after a successful return. A nonzero script status is not a VM failure and
does not shut down Flax. Hot reload preserves the last status and does not rerun
main; Reload restarts. Execute("main") explicitly invokes the selected program
entry again. A graph node named main is ordinary code and never runs at startup.

Without the marker the module is a library in VoidAssembly and C++: no native
main wrapper is generated. The host can load library-only source without a graph
instance, and Execute("Library.Node") can invoke supported no-argument methods
(ExecuteFloat supplies one float). A selected graph can still supply its normal
Tick/Draw/Destroy host callbacks. The generic actor API does not marshal arbitrary
outputs. Library compilation does not invent an entry from a function named main.

Generated C++ for a marked program includes int main(), initializes an int status
to zero, calls the lowered entry and returns that status to the process. The
all-functions and fully optimized output modes both preserve this entry.

## Exports

`[Export]` on a node/asm marks its compiled callable as exported. Marking a
library or graph applies to its contained concrete functions, including graph
accessors; graph data and library globals carry native visibility too. External
events remain imported declarations, not synthesized export implementations.
Exports do not become program entries and are never run automatically.

VoidAssembly retains IsExported metadata and emits [Export] on lowered function
declarations. C++ uses VS_EXPORT, mapped to Windows dllexport or default ELF-style
visibility, without changing C++ name mangling or forcing a C ABI. Full
optimization keeps exported functions and dependencies even when unreachable
from main. In library mode with exported functions, these are the automatic
roots. Without any exports or explicit caller roots, all concrete library
functions remain available. No template instantiation is inferred for an export.

## Typed buffer operations and mixed execution

```cpp
new r0, vector3[200];
fill r0, vector3[200], 0;
copy r0, vector3[10..20], r1, vector3[10];
free r0;
cast int[r2], float[r3];
rcast int[r2], float[r3];
```

Ranges use exclusive ends. The type scales element indices into byte offsets;
fill is memset (a repeated byte), copy is source-first memcpy, and new/free use
tracked allocations. Copy source bytes must fit the destination range; spans
of known allocations must fit their buffers. New accepts a count, not a subrange.
Scalar field load/store retain value semantics. Aggregate load returns its
storage address; `.Data` explicitly requests an address, including array data.
A scalar temporary whose address is taken is kept in real frame storage.
Aggregate store is rejected instead of replacing its pointer.

Cast/rcast now operate on typed source/destination addresses, not register
values. Standard-library numeric casts use this form too. Checked numeric
conversion and equal-size bit reinterpretation have distinct behavior; no
user-defined record conversion call is invented.

InterpreterHost.Memory can supply a MemoryHeap shared by every node in a program.
The Flax host supplies one and retains it across compatible live replacement.
Each allocation records its exact base, byte size and alignment. Free rejects
interior/unknown/double-freed addresses; final shared-owner teardown releases
remaining allocations. Nodes and generated native code can share this allocator
through `VoidScriptGenerated::vs_bind_memory_heap`. The native handle retains
allocator ownership; passing null unbinds it. Allocations can cross backends in
either direction and still be checked/freed by the shared heap. MemoryAddress
values themselves remain non-owning. Addresses of local/host storage retain the
lifetime of that storage; copying an address does not extend it.

Buffers allocated by unrelated native allocators are not automatically adopted.
Tracked allocations must be released through the shared heap, not an external
raw free that bypasses its metadata. Access to unregistered host/native memory
uses the supplied range as its capacity contract. Shared heap operations are
serialized by the host, like VM execution.

Validation: NativeProjection/Run.cmd executes typed range/cast tests in raw and
optimized interpreters, then compiles both C++ modes. The generated test programs
link the actual interpreter and exchange allocations with native functions in
both directions. RunTypedMemoryNative.cmd repeats those generated native tests
without regenerating them. These checks cover vector3 layout, array addresses,
scalar members, range bounds, memset byte patterns, casts, allocation ownership
and rejection of legacy memory operand forms.

## Companion application source and screen API

ApplicationLibraryPath is an optional additional source unit. It composes before
the standard/native defaults and retains callable bodies, exported APIs and
library storage. The primary source's containers override matching companion
containers, allowing a frontend Entry to reuse a headless library. Compile,
C++ previews, Reload and the background watcher use the same composition.
Changes in either library file invalidate pending builds and compatible state
survives replacement. Standard defaults' library storage is retained even when
their function bodies are demand-driven.

ScreenHost.h is a small C++ rendering/input boundary. It is an explicit root of
the `.VoidProject` settings read by native `VE_Reflect bind`, so compiler reflection generates the
VoidScript.Screen API and typed bridges automatically. It uses no application
field names or game rules. Render2D and keyboard implementations remain in C++;
the visual frontend is an ordinary script. The screen component adds the Draw
context to the generic interpreter's program lifecycle.

The runnable example is Content/Examples/HL-Tetris.scene. See its companion
HL-Tetris-Screen.md for component paths and controls. The base interpreter's
neutral defaults and the project's default scene remain unchanged.

## Reflected native Window bases

The generated host catalogue now includes `FlaxEngine.Window`. Native base
constructors execute only when a script calls base.Make with the reflected
arguments. Merely declaring a constructor does not reject or construct a module.
The host uses a persistent reflection catalogue so generated-source expansion
never holds a pointer to a temporary catalogue.

`NativeLifetime.h` supplies Flax allocation, exception cleanup, DeleteObjectNow
finalization and ScriptingObject.Deleted observation. Native deletion clears VM
graph aliases and cleanup is deferred until active VM calls return. This is native
instance binding, not JIT generation of new native vtable overrides.

## Runtime native compilation

Enabled=false emits configured C++ output without running a VM or loading native
code, allowing the host build system to handle generated C++ where configured.
With Enabled=true, JustInTimeCompile enables saved-edit jobs. PreferedCppCompile
uses matching cached native code immediately; a cold clang++ build runs on a
background job while the interpreter remains runnable. Compatible completed builds
can then promote the active instance into a versioned native module. Selected entries execute direct C++
functions. The host prepares the interpreter first, so generation, build, linking
or loading failure leaves a runnable fallback. UsingNative and NativeDiagnostic
expose the outcome to C# and the inspector. CompileCpp still generates previews.

Project compiler arguments, definitions, includes, libraries and output paths are
used by the build. See ../../../VoidProject.md for optional compiler settings,
cache files and supported state transfers. Native managed/pointer state currently
requires Reload when a live replacement cannot safely preserve it. Native calls
are never replayed through the interpreter after they have started.

Validation: Tests/NativeModule/Run.cmd exercises DLL exports, graph/library calls,
instance isolation, reflected state, ABI rejection and unload. RunHost.ps1 checks
actual Flax compilation/loading, cache reuse and interpreter fallback.

Shared graph, struct and Wildcard storage now uses runtime ABI 2. See [RuntimeLayout.md](../Core/Runtime/RuntimeLayout.md) for the canonical layout, lifecycle behavior, validation and module lifetime boundaries. The layout regression and current HL Tetris host tests supersede the older backend limitation notes above.

The UI editor pumps `VEInterpreter.UpdateCompilation()` from EditorUpdate. Other
hosts can call the same method between VM invocations; it polls saved changes and
consumes source/native jobs without running Tick. IsCompiling covers both job
stages. Jobs for old source/settings revisions are discarded. Native callback
leases transfer to compatible replacement methods and receiver slots, preserving
the actual native window. Invalid edits leave the last successful instance active.

Tests/WindowProjection/RunLive.ps1 now verifies two saved edits, state/callback
preservation, compilation failure and recovery. Tests/NativeModule/RunHost.ps1
checks interpreter-first startup, background native promotion/cache reuse, compiler
and loader failure, Enabled=false C++-only updates, and JustInTimeCompile=false.

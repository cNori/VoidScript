# VoidScript Language Specification

Version: 0.8

Compositional array/group formats and template-selection design revision.

## Native reflection generator

Build the standalone C++ libclang tool with `Tools/BuildVEReflect.cmd`. Run `Binaries/Tools/VE_Reflect.exe bind` to regenerate the Flax host bindings from the discovered `.VoidProject` source settings. Python is not required for reflection or binding generation. See [native tool commands and tests](Tools/VEReflect/README.md).

## Overview

VoidScript is a compiled language.

The compiler currently lowers typed Void Assembly for a standalone interpreter
and generates C++. The language also serves as the saved form of visual graphs.

## Blueprints: named compile-time generators

A `blueprint` generates members in its receiving declaration. It is not a
runtime type, object, shared class or implicit struct/library wrapper. Existing
graph templates retain their current shared class storage and lifecycle rules.

```voidscript
blueprint Array<T>
{
    MemoryAddress Data;
    ulong Size;
    node Make() { }
}

struct Init { int Value; }

graph Test
{
public:
    Array<Init> Array;
}
```

The named declaration `Array<Init> Array;` is a compile-time expansion site.
Its members are inserted into the receiving graph, equivalent to:

```voidscript
graph Test
{
public:
    MemoryAddress Array_Init_Data_Array;
    ulong Array_Init_Size_Array;
    node Array_Init_Make_Array() { }
}
```

`Array.Make()` resolves to `Array_Init_Make_Array()`. `Array.Data` resolves to
`Array_Init_Data_Array`. The expansion label `Array` occupies no runtime
storage and cannot itself be read, returned, passed as a parameter or referenced
with `&`. A declaration with an initializer is invalid:

```voidscript
Array<Init> Array = defaultValue; // error: blueprint expansions have no initializer
```

### Blueprint bases and native C++ subclasses

A blueprint may appear in a graph's base list. Its declarations are inserted into
that graph, while the blueprint's own bases replace the generator in the runtime
base list. `base.Member(...)` statically selects the inserted base implementation
and implicitly uses the current graph receiver. A derived declaration hides base
declarations of the same name; base implementations remain separately callable.
The saved source is unchanged.

```voidscript
graph Window : FlaxEngine.Window
{
    node Make(in const FlaxEngine.CreateWindowSettings& settings)
    {
        base.Make(settings);
    }
    node Copy(in const Window& other)
    {
        base.Copy(other);
    }
    node Destroy()
    {
        base.Destroy();
    }
}
```

The native projector can emit class blueprints with an explicit native graph base.
In C++, the graph payload `Window::Data` actually derives from the native class;
its inherited native fields are not duplicated as script fields. Generated
`NativeCppConstructor(signature)` and `NativeCppCopyConstructor(signature-or-type)`
nodes construct that native base using the declared inputs. A derived Make must
call its base Make before accessing instance data. Base destruction is finalized
once with the complete graph payload, rather than calling a native destructor
twice. Native lifecycle nodes must survive script-body inlining even when their
source body is empty. `BaseImplementation` marks private compilation-view entries;
`NativeCppDestructor` identifies the native finalization declaration.

Constructor metadata distinguishes default, copy, move, converting, defaulted and
deleted declarations, while separate compiler traits report default/copy/move
constructibility and destructibility, including implicit members. Constructibility
is expression availability; move-constructible does not prove a distinct move
constructor exists. Compiler-proven implicit default/copy constructors and
accessible destructors receive explicitly labelled generated lifecycle bridges.
No parameterless overload is invented for a constructor with required parameters.

The interpreter follows the source call chain: Make runs script code, and only an
executed base.Make invokes the reflected native constructor. Without that call,
the native base remains unconstructed; native member access reports an error and
native destruction is skipped. Required constructor arguments must be explicit.
Native allocation and deletion use matching compiler-generated callbacks. Native
copy construction preserves the native class's copy semantics. Script fields
remain VM-managed rather than becoming a JIT-compiled C++ subclass.

A native lifetime policy may override allocation/deletion and observe external
native destruction. The Flax host uses its allocator, DeleteObjectNow cleanup and
ScriptingObject.Deleted notifications. Native self-deletion invalidates all graph
aliases; graph cleanup waits until active VM calls return. C++ source generation
still needs its own host ownership policy for native payload self-deletion.

### Parameters and expansion

- `<T>` is shorthand for `<Wildcard T>` on blueprints. Existing graph template
  parameter syntax is unchanged.
- Fixed type parameters can use the existing categories such as `graph`,
  `struct`, `enum` and `interface`. Value parameters use the existing
  `const uint Count` form and must receive an in-range integer literal.
- A trailing type pack is written `Params...` or `Wildcard... Params`.
  Zero, one or multiple type arguments can bind to it. `Params...` forwards
  the pack to another generator/native specialization; `Params.Count` is a
  compile-time `ulong` count. Packs are blueprint-only in this revision.
- Blueprints can contain named blueprint declarations. These are expanded into
  the same receiving scope after substitution. Each named expansion has its own
  generated members. Generated field names must not collide with existing fields.
- Generated identifiers follow `Blueprint_Arguments_Member_Instance`, using
  underscores for qualified-name/type punctuation. Empty packs contribute no
  argument component. Nested expansion names incorporate their outer expansion.
- Function parameters and locals retain their names when shadowing a generated
  member; `this.Member` still names the generated member of the receiving graph.
  Ordinary comments and string literals are not treated as member references.
- Unqualified members inherit the insertion site's access. Explicit access sections
  inside the generator remain effective. Explicitly generated structs, graphs,
  interfaces and libraries retain their ordinary rules.

The prepass order is blueprints, then macros, then preprocessors, before
ordinary lowering and optimization. The blueprint prepass must traverse the
complete declaration tree, including macro definitions, before macros are
evaluated or inlined. Blueprints may generate macro nodes and macro definitions
may contain blueprint declarations. No runtime blueprint values are created.

A macro placement receives its own generated fields in the caller's graph (or
library storage for a library caller). Calling the same macro at two source sites
creates two sets of fields; invoking one site again reuses that site's fields.
The prepass prepares private, site-specific macro declarations and resolves their
blueprint members before ordinary macro expansion. It also visits nested macro
calls and blueprint definitions inside macro bodies. Subsequent VoidAssembly
storage optimization may reuse fields where lifetime and usage permit it.

Expansion runs on a separate compilation view; saved source, comments and layout remain unchanged.
An expansion adds neither a reference counter nor an extra runtime receiver.
Generated graph fields belong to each receiving graph instance. A generated
`Make`, `Copy` or `Destroy` is an ordinary generated function: declaring the
blueprint does not call it automatically. Normal node/ASM/macro flow and
inlining rules apply after declaration generation.

Invalid arity, argument category, value range, unforwarded packs, runtime-style
blueprint use, initializers, generated field collisions and recursive expansion
beyond 64 levels produce diagnostics. This revision provides declaration/token
substitution and named insertion; it does not add a general compile-time
execution VM. Existing ASM preprocessors still run in their normal phase.

### Native C++ reflection

C++ class-template families can be projected into read-only blueprints. The
Delegate generator explicitly emits a native data-mirror struct and an associated
library inside its blueprint body. These are output declarations, not implicit
runtime behavior of the blueprint:

```voidscript
[Namespace("FlaxEngine")]
blueprint Delegate<Params...>
{
    [NativeCppType("Delegate<Params...>"), NativeCppHeader("Engine/Core/Delegate.h")]
    struct Data
    {
    protected:
        long _data; // C++: volatile intptr; exact layout from native reflection
    }
    library Data
    {
        [External("C++", "Delegate<Params...>::Capacity")]
        event Capacity(in const Data& this, out int value);
    }
}

graph UIHost
{
    FlaxEngine.Delegate<float> Changed;
}
```

`UIHost.Changed.Data` names the generated native data type. Native names and
selectors are specialized using C++ type spellings. Compiler-derived layout and
ABI validation run again after generation. Each native specialization still
requires its compiler reflection entry; an unreflected native specialization
fails explicitly. Generated C++ references the original C++ specialization, and
the interpreter calls the corresponding native bridge. Nontrivial native objects
must be provided through valid native lifetime management; a blueprint does not
make raw byte initialization/copying valid for them.

## Void Assembly

Void Assembly (VASM) is an intermediate format that maps well to native assembly, WebAssembly, and Void Assembly bytecode.

Due to limitations of WebAssembly and low-level targets, VASM contains a custom instruction set.

### About Void Assembly

As mentioned above, due to platform limitations, Void Assembly uses a custom instruction set.

The instruction style is inspired by IC10 chip instructions from the game *Stationeers*.

## Compilation, programs and exports

Source files use `.VoidScript`. Lowered textual assembly uses `.VoidAssembly`
or `.VoidScriptAssembly`. The current implementations are the standalone
interpreter and C++ generator. Native assembly, WebAssembly and GPU emission
are target designs, not completed backends.

A program has exactly one marked global library:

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

`ProgramEnttry` is the attribute's current spelling. Only `node main(out int
errorcode)` or its `asm` equivalent is accepted. It has one mutable, nonreference
int output, no other parameters, no overloads and no pure/const/async/cpu/gpu
modifier. The output's name does not affect its signature. An event or macro
cannot be the entry. No marker means a library; a graph method called `main` is
an ordinary method and is not started implicitly.

`[Export]` on a callable, library or graph retains its callable API in fully
optimized output; container export applies to its members. Native output marks
exports for visibility, but does not imply `extern "C"` or a stable C ABI.
Ordinary optimization keeps all concrete functions. Full optimization retains
program entry, exports, explicit roots and dependencies; a library with no
exports or roots retains its concrete callable API.

The C++ generator normally emits an OS `int main()` for a marked program.
Embedders can set `CppGenerator::Options::EmitProgramMain=false` and call its
exported entry themselves. This changes the wrapper, not entry validation or
function reachability. Library fields become independent globals named
`<library>_<field>`; no synthetic library object is allocated.

## MemoryAddress and raw memory

`MemoryAddress` is a pointer-sized, nullable, nonowning address. It maps to
`void*` in generated C++. `null` is its null literal. It is not an integer;
implicit integer conversion and address arithmetic are rejected. A const address
means a const pointer holder, not a pointer to const data.

The canonical operand table and execution-transfer rules are maintained in
[Void Assembly specification](Source/VoidScript/Core/ASM/Specification.md).
The parser, type resolver and instruction validator enforce that fixed ISA;
lowering must not introduce new instructions to encode control flow.

| Instruction | Operands | Meaning |
|---|---|---|
| `load` | `r0, storage` | Read a scalar; aggregate storage yields its address. `storage.Data` explicitly obtains storage's address. A literal is not storage: use `move r0, 0`. |
| `store` | `r0, storage` | Write a scalar. Replacing an aggregate with a pointer is invalid. |
| `new` | `r0, Type[count]` | Allocate a tracked buffer; put its address in r0. |
| `free` | `r0` | Free an exact allocation base; null is accepted. |
| `copy` | `r0, TypeA[first..last], r1, TypeB[first..last]` | Copy source bytes to the destination, with no element conversion. |
| `fill` | `r0, Type[first..last], byteValue` | Memset the selected bytes using the low byte of byteValue. |
| `cast` | `TypeA[r0], TypeB[r1]` | Convert one value at source address r0 into destination address r1. |
| `rcast` | `TypeA[r0], TypeB[r1]` | Copy one value's bits; source and destination sizes must match. |

For ranges, `[count]` means `[0,count)` and `[first..last]` is half-open.
Bounds are nonnegative integers or integer registers. With base A:

```
start = A + sizeof(Type) * first
bytes = sizeof(Type) * (last - first)
```

`fill r0,int[10..200],1` fills 190 integers' worth of bytes with 0x01; it does
not assign integer 1 to each element. `copy` uses memcpy semantics, so callers
must avoid overlapping source and destination. The source byte count must fit
the destination range. In cast syntax brackets hold an address, not a count.
Numeric casts convert values; user-defined conversion dispatch is not inferred.

The standalone `MemoryHeap` tracks allocation size and alignment. The VM checks
tracked bounds and rejects unknown/interior/double frees. Final heap-owner
destruction frees remaining allocations. Freeing does not clear other address
holders. Foreign/native storage can supply addresses, but its unregistered
capacity remains the caller's contract. Address-of a local does not extend that
local's lifetime. Raw memory operations do not construct/destroy graph or
Wildcard ownership.

`InterpreterHost.Memory` supplies one shared program heap. Generated C++ can
join it through `vs_bind_memory_heap`; its handle retains allocator metadata.
This permits allocation in the VM and release in generated code, or the reverse.
Hosts serialize access. These hooks do not implement a native module loader.

## Native external boundary

An event denotes a callable/function-pointer contract, not an executable body.
`[External("C++")]` resolves it against generated native binding metadata. A
unique compatible signature is required. An explicit C++ signature can select
the native target, but does not bypass ABI checking or synthesize conversions:

```cpp
library NativeMemory
{
    [External("C++", "void* ::memcpy(void*, const void*, size_t)")]
    event Copy(in MemoryAddress destination, in MemoryAddress source,
               in ulong bytes, out MemoryAddress result);
}
```

The selected platform must actually define compatible `size_t`/ulong widths and
supply reflected metadata for that function. `MemoryAddress` maps to exact
`void*`, or `const void*` on a compatible input. Typed pointers, pointer-to-pointer
signatures and conversions which discard pointee constness are not guessed.

External parameters must be concrete: arrays of any shape (including `int[200]`),
symbolic extents, dynamic arrays, exec, Wildcard and unresolved generic category
types are rejected. Native templates are not instantiated automatically. Use
concrete records or address/count inputs and explicit source conversion nodes.
Internal source nodes may specialize compile-time array extents and dependent
Wildcard types; that does not make an external generic signature valid.

## Lowering and standard source

`Content/Standard/Standard.VoidScript` is the shared scalar and flow library.
Literal-backed structs such as `struct bool : const bool` supply writable runtime
storage using compiler-known literal layout. The built-in literal remains
read-only. Field and parameter ownership rules below distinguish values,
references, graph handles and Wildcard storage.

ASM and macros expand into their caller. Preprocessing (`#for`, `#coppy`, `#end`)
runs before optimization. Compile-time exec-array extents generate concrete
outputs, not one array-valued wire. A non-pure node with no declared exec pins
gets implicit execute/then; once any exec pin is declared only the explicit
signature applies. Pure nodes have no implicit exec pins. Nested pure calls can
select `.output`; an unqualified value requires one usable output. Unused
outputs may be discarded.

`jump` transfers without a return continuation; `link` inserts an exec body with
a continuation. `call` invokes a node/event with its own register ownership.
Inlining shares the parent's registers. No recursion is allowed. Label operands
are not ordinary selectable values. Registers are r0 through r99; no implicit
register stack or instruction-budget checks are introduced. Explicit allocation
is needed for additional raw storage.

`yield` is a synchronous no-op. Async execution uses the host's yield hook when
provided; it guarantees neither a delay nor exactly one CPU cycle. Task dispatch
belongs to the host. `trap` stops execution with a diagnostic; `debugbreak` asks
the host debugger to pause and otherwise continues.

## Maintained example and validation

[HL-Tetris](Content/Examples/HL-Tetris.VoidScript) is the maintained, headless
application example. Its buffer helpers, input state and deterministic randomizer
are implemented in VoidScript. It has no invented native host calls. Entry.main
initializes the game; Tick consumes input; Draw writes a 10x20 color/opacity
snapshot; Destroy frees the explicit board and bag allocations. The companion
HL-Tetris-Screen frontend presents the snapshot using generated C++ bindings.

Run `Tests/HLTetris/Run.cmd` for source preservation, lowering and execution checks.
Old authored examples and generated listings are retained only as exact text
fixtures under `Tests/Reference/Legacy`, with their source paths and SHA-256
hashes in its manifest. They are historical regression inputs, not current
language examples. Generated native binding sources remain separate build inputs.


## Void Script Format

A VoidScript program is composed of:
- libraries
- graphs
- enums
- structs
- interfaces

### Library

A library is a collection of static functions and global variables.
Libraries may contain:
- asm nodes (Void Assembly blocks)
- macro nodes (macros)
- node nodes (functions)
- event nodes (function pointers)
- global variables

### Graph

A graph is a reference-counted shared object containing functions and variables.
It is **not** an ordinary struct value. A variable of type `GraphName` normally
stores an owning handle to an instance, rather than a copy of that instance's data.

Graphs must implement user-defined `Make`, `Copy` and `Destroy`. Graphs may contain
asm nodes, macros, normal nodes, events and variables. Struct lifecycle routines
are compiler-generated because structs contain data rather than user-defined
construction/copy/destruction policy.

Every actual struct or graph construction invokes Make. Native zero/value
initialization is not a substitute for that language-level construction step.
Struct Make initializes the declared fields; generated Copy and Destroy follow
the fields' lifecycle requirements. Literal-backed structs use their known runtime
storage type (for example compiler const bool -> runtime C++ bool), without an
extra scalar alias/wrapper.

Graph copying follows the user-defined Copy implementation. It may construct an
independent graph, or output the same instance (`this`) to avoid copying a heavy
payload. The compiler must not impose a deep-copy implementation. Publishing the
same instance as an additional owning result retains it; publishing a newly
constructed instance adopts its initial owning reference. Ownership bookkeeping
must not recursively invoke Copy when forwarding/adopting that result.

#### Owning graph handles

Ordinary graph handles participate in reference counting by default:

```text
GraphName owned;
```

- Creating another owning handle to a live graph retains the same instance.
- Graph value copies use the user-defined Copy policy. If its result is the same
  instance, only the ownership count changes; the payload is not copied.
- Retaining/forwarding an already-selected owning Copy result is bookkeeping,
  not another invocation of the Copy node.
- Releasing an owning handle releases its contribution to that count.
- Replacing an owning handle must retain the new referent and release the old
  one with a valid lifetime throughout the operation, including self-assignment.
- `const` does not suppress retention or release. A readonly owning handle is
  still an owner and still keeps its referent alive.

A successfully constructed graph starts at RefCount 1 before its Make body is
entered. Each additional owning reference increments that count. Releasing one
decrements it. The transition from 1 to 0 invokes the user-defined Destroy exactly
once and releases the payload; intermediate decrements do not invoke Destroy.

The graph's lifetime follows its owning references. Reference counting alone
does not collect owning cycles; non-owning links are explicit, not inferred.
Automatic lowering of ownership operations remains implementation work; this
section specifies their required meaning rather than claiming it is complete.

#### Graph fields and soft references

Fields in graphs, structs and libraries may explicitly opt out of ownership:

```text
GraphName owned;
softref GraphName borrowed;
```

`softref` belongs to the field declaration, not to the graph instance globally.
Creating, copying or assigning a soft-reference field does not increment the
referent's owning count. Releasing or overwriting that field does not decrement
the owning count either: it never acquired an owning reference. Other normal
handles to the same graph retain their ownership behavior.

Copying a containing struct must preserve each field's policy: owning graph
fields retain their referents, while soft-reference fields remain non-owning.
Library fields have the same owning/non-owning distinction; being global does
not make a field implicitly soft. A soft reference does not keep a graph alive,
prevent its destruction or call `Copy` to produce another object.

The specified field syntax is `softref GraphName name;`. It is graph-specific:
it does not make structs, enums or scalars reference-counted. The old
`<GraphName>& name` spelling is not soft-reference syntax.

Soft references must support lifetime queries even after their referent is
destroyed; a raw pointer null check is insufficient. The concrete control-block,
identity/generation or invalidation mechanism remains a runtime implementation
choice. Any clearing policy must preserve enough state for the graph validity
contract below; it must not confuse a destroyed instance with a never-set handle.

#### Standard graph validity queries

The standard graph API must provide `Graph.IsValid(value)` and
`Graph.IsDestroyed(value)`. These names denote typed operations over graph
handles, not new ASM instructions or arbitrary pointer probes. The generic graph input accepts concrete graph handles while retaining their concrete type identity.

| Handle state | `Graph.IsValid` | `Graph.IsDestroyed` |
|---|---|---|
| Empty/never assigned | `false` | `false` |
| Refers to a live graph instance | `true` | `false` |
| Identifies a graph instance whose lifetime has ended | `false` | `true` |

`IsDestroyed` is not simply `bool.Not(IsValid(value))`: an empty handle has never
identified a destroyed instance. Destroyed handle identity must not become valid
again if the allocator reuses the same object address for a different graph.

The operations inspect runtime-owned lifetime information. They must not
dereference released graph storage, call a node on the dead instance, or rely on
a user-defined field such as `alive`. The check itself must work on invalid
referents; dispatch therefore cannot require invoking a method through the
referent. A function named `Destroy` alone is not evidence that the runtime has
performed a lifetime transition; runtime lifecycle handling owns that state.

Both queries are readonly and have no lifetime side effects. They do not retain,
release, resurrect, copy graph state or convert a soft handle into an owning one.
They are applicable to owning handles and soft-reference fields. Bindings must
read a valid handle slot without creating a temporary owning copy just to ask
whether the referent is alive.

A validity result describes the state observed by the query. It does not by
itself guarantee lifetime for a subsequent use across another thread, an async
suspension or another destruction point. Access must still satisfy the graph
ownership/borrowing rules; any atomic validate-and-retain operation needs its
own specified contract.

**Implementation status:** the core script implements Graph.IsValid using the
readonly runtime-owned Graph.RefCount metadata operand. The interpreter requires
an explicit InterpreterHost.GraphRefCount provider. GraphLifetime supplies
generation-tagged identities, retain/release, destruction and safe stale-handle
queries. Its host must serialize access and keep the service alive while handles
can be queried. No dead payload is dereferenced. Hosts using raw addresses are
not silently converted to tracked handles. Automatic source-level owning/softref
lifetime insertion and the source Graph.IsDestroyed binding remain pending.

#### Generic categories and reflection

Lowercase graph, interface, struct and enum in type position are category
constraints. A concrete type matches only its own category and compatible array
shape. Overload lookup prefers concrete signatures, then category signatures,
then Wildcard. Matching does not erase the concrete symbol identity or supply
an unknown aggregate layout. Generic output/mutable reference execution still
requires concrete specialization; category matching is not a writable cast.

Reflection must preserve that concrete identity, including through Wildcard.
The intended VEReflect.GetType(value) operation returns type metadata rather
than reinterpreting payload memory. Metadata for editor parameter drawing must
include type/category, shape, flow, const/reference flags, defaults and source
attributes. Attributes remain universal host-interpreted metadata, not a closed
compiler list of editor controls. Runtime construction requires a resolved
layout, an available constructor and host permission for the type/operation.
The runtime Wildcard owning value and static any.Type specialization are described below.
VEReflect.GetType, runtime dispatch and arbitrary reflected construction are not implemented yet.
Current SymbolId values are compilation-local, not serialized stable type IDs.

#### Wildcard values and dependent types

Both `wildcard` and `Wildcard` spell the same language type. A Wildcard parameter
retains the actual input type rather than erasing its identity to a scalar.

`any.Type` refers to the type carried by parameter `any`. For a statically known
argument the compiler generates a typed declaration, substituting that type in
the signature and dependent references. For example:

```text
asm Identity(in const wildcard any, out any.Type value) pure
{
    load r0, any;
    store r0, value;
    ret;
}
```

Calls with int and float produce separate typed variants. A second parameter's
dependent type is written using its own name, such as `other.Type`; unrelated
Wildcard pins are not implicitly unified. Bare Wildcard outputs need their own
connection type. Const, reference, flow and source attributes are preserved.
Specialization creates a separate compilation declaration and leaves the saved
source unchanged. Runtime-bound arguments do not become guessed static types.

The runtime representation is an owning `VoidScriptRuntime::WildcardValue`.
Ordinary scalars, arrays and structs own their contained storage. A value copy
creates independent storage; moving transfers ownership. Scalar/enum data can
use trivial copies. Structs with nontrivial storage require type-specific copy
and destruction hooks (or compiler-confirmed trivial-copy metadata). No managed
boxing or conversion of the actual payload representation is involved.

A graph-valued Wildcard owns a shared graph reference. Copying retains it and
releasing drops it. Its `void** DataRef` points to a stable shared graph control
slot. Explicit destruction clears that slot for every copy. The control remains
alive while references exist, including after registry slot reuse or shutdown;
old values cannot start referring to a replacement graph. Non-graph values stay
valid when their bytes are zero or a contained pointer is nullptr. An unbound
Wildcard is not a value; a bound graph value is null when its graph is gone.

`wildcard&` borrows the Wildcard container at a call boundary. It does not turn
the contained value into a soft reference. Readonly access remains separate from
validity. Each value owns its type identity metadata; native copy/destruction hooks
must remain loaded while their values exist. Interface payload handling is deferred.
Registry access remains serialized by the host. This ownership contract does not add memory
instructions or enable runtime type-dispatch execution in VoidAssembly yet.

`WildcardSpecializer::Generate` and LLMLink `node.specialize` expose generated
source and a specialization key. Runtime arguments return a runtime-dispatch
requirement rather than an invented typed function. Readonly, type-independent
queries such as `wildcard.IsValid(Value)` can execute without payload dispatch.
The standard helper reads readonly `.IsValid` metadata using existing instructions.
Automatic runtime dispatch
and memory forms such as `new r0, any.Type[r1]` still await the revised
VoidAssembly instruction contract. Substituting that source type is supported;
validating or executing the new allocation form is not enabled by this change.


Owning native graph data should be registered with `GraphLifetime::CreateOwned`.
Its generated C++ destructor destroys Wildcard fields after the graph destructor
body, releasing their held graph references. Borrowed `Create` retains its existing
caller-managed payload lifetime.

#### Graph parameters: handles versus references

Node parameters retain the normal `in`/`out`, `const` and `&` syntax. `softref`
is not a node-parameter modifier, and `&` must never be translated into `softref`
implicitly. Borrowing a handle slot and storing a non-owning graph handle are
different operations.

| Input parameter | Local representation | Ownership and access |
|---|---|---|
| `in GraphName value` | Local owning handle copy. | Retains the same graph for the invocation; the local handle may be replaced. |
| `in const GraphName value` | Readonly local owning handle copy. | Still retains the graph; the local handle cannot be replaced. |
| `in GraphName& value` | Mutable reference to the caller's handle slot. | No independent handle copy or retain/release pair merely for passing it; replacing the handle updates the caller's slot. |
| `in const GraphName& value` | Readonly reference to the caller's handle slot. | No independent owning copy merely for passing it; the node cannot replace the handle through this reference. |

`in const GraphName` is valid and useful: it retains the graph independently of
later changes to the caller's handle while prohibiting replacement of its local
copy. It does not duplicate graph state, and it is not a soft reference.

A borrowed `GraphName&` must refer to a live handle slot for every use. The
referent must also remain alive while accessed. There is no new owner merely
because a reference parameter exists. Replacing an owning slot through a mutable
reference must perform that slot's normal retain/release operations; the absence
of a parameter copy does not suppress ownership updates caused by assignment.

**Still to define:** binding borrowed parameters to soft-reference fields,
promoting a soft field into an owning parameter, and retaining/pinning borrowed
handles across async suspension or external lifetime changes. None may silently
assume that `&` supplies ownership or that a soft field is still valid. No unchecked
soft-to-owning conversion or automatic soft-parameter behavior is specified.

#### Graph output parameters

Graph results also require handle semantics rather than copying object data:

| Output parameter | Required distinction |
|---|---|
| `out GraphName value` | Owning handle result. Under the current provisional value-output rule, publication transfers/copies the result handle with correct retention, not graph state. |
| `out GraphName& value` | Mutable reference to an external handle slot; writes affect that slot and must respect its ownership policy. |
| `out const GraphName& value` | Readonly reference result; valid slot/referent lifetimes are required. General reference-result binding remains incomplete. |
| `out const GraphName value` | Remains reserved under the ordinary output-const rule until initialization-only output semantics are defined. |

Automatic source-level promotion from `out GraphName` to `out GraphName&` is not
settled. Backend use of a native reference for transporting an owning value
result must not silently change its source-level ownership, publication timing
or aliasing. Completion/async behavior must preserve the result's lifetime.

#### Const access and enforcement status

For the parameter tables above, the minimum defined restriction is on the handle
slot: `const` prevents replacing that slot through the parameter. Whether it also
restricts writes to graph members or calls to mutating graph nodes needs a
separate graph-object constness rule. No deep/global immutability is implied, and
the spec must not confuse readonly handles with immutable graph objects.

The axes remain separate:

- `softref`: field ownership and reference-count participation.
- `&`: aliasing/passing mode, never automatic soft ownership.
- `const`: write access, with graph-member constness still to be completed.
- `in` / `out`: data flow and binding restrictions.

General automatic graph ownership lowering, soft-reference invalidation,
reference-result lifetime validation and the async borrowing rules are not yet
fully implemented. The native interpreter host currently accepts host-supplied
graph storage; this is not evidence that the full ownership contract is enforced.

### Interface

An interface is a collection of events.  
Interfaces may only be applied to graphs.

### Struct

A struct is a value type. Values are copied unless a declaration explicitly uses
`&`. Struct extension combines the fields of the derived and base declarations:

```text
struct B { int b; }
struct A : B { float a; }
```

A's lowered storage contains both `a` and `b`. The source type remains A;
flattening does not introduce another runtime object. Cycles, unknown/non-struct
bases and duplicate flattened field names are invalid. Field offsets and padding
belong to the target backend, not to source-order guesses.

#### Compiler literal storage

The core script declares value APIs over compiler-supplied literal types:

```text
struct bool : const bool
{
    asm Make(out bool value) pure
    {
        move r0, false;
        store r0, value;
        ret;
    }
}
```

Here `const bool` denotes the known literal representation. `bool` is typedef-like
in storage: it reuses that representation and adds the type's API. The compiler
can describe its backing field automatically; no extra wrapper allocation or
second value is required. A literal-backed struct may define API methods but may
not add instance fields that would change the aliased representation.

`true` and `false` are readonly literal values. Copying one into writable `bool`
storage produces a mutable runtime value. Declaring `const bool` can also create
readonly **runtime** storage: `const` alone never requires compile-time evaluation.

The shared definitions live in [the core script](Content/Standard/Standard.VoidScript).
Imported core source is editor-readonly but remains available for source/assembly
inspection and debugging. This is separate from the mutability of program values.

### Enum

An enum is a collection of constant values.

Enums are copied by default.  
Enum values cannot be mixed between types.

Enums may contain:
- values

## Compositional type formats: arrays and groups

The source parser and type resolver implement recursive array/group formats,
including required member names, optional named array-element groups, dimensions, attributes, nominal leaf
binding and recursive overload matching. Native parser/resolver tests are in
`Tests/FormatParser`; `Tests/FormatSyntax` separately checks the design grammar.
The interpreter and C++ backend also support composite group storage, owning
array descriptors, recursive defaults, flat indexed/member access and deep value
copies. Fixed one-dimensional scalar arrays keep inline storage consistently, including
inside groups. Other array descriptors contain a contiguous element pointer and runtime count;
explicit extents allocate the flat product. Nested initializer rows use row-major
order (last dimension contiguous), check each supplied row, and zero/default-pad
omitted entries. Direct callable value parameters deep-copy composite ownership. Inline ASM
currently requires aggregate inputs by reference; implicit aggregate copies during
ASM expansion are rejected rather than aliasing the caller. Indexed access currently takes one flattened integer index;
coordinate-list indexing and symbolic runtime shape construction are separate work.
Container template headers and field/local array implementation selection are implemented.
General nested format-member implementation selection and GPU lowering remain separate work. Runtime graph-owned composite state
requires Reload across source edits; other compatible composite state migrates
by deep copy.

### Format constructors

- `[]` describes an array of an element format.
- `{}` describes a synthetic group, similar to a tuple or anonymous struct.
- Group members are themselves complete format types, so either constructor can
  appear inside a group member's type.
- `Wildcard{...}` derives a synthetic type from the group members.
- `Wildcard[{...}]` derives that group type and then an array of it. The outer
  `Wildcard` is a format-inference marker here; it does not box every member.

An abbreviated grammar, with attributes omitted for readability, is:

```ebnf
format_type        = [ "const" ], type_name, [ group ], { array_suffix } ;
array_suffix       = "[", [ dimensions | element_group, [ ",", dimensions ] ], "]" ;
element_group      = group, [ identifier ] ;
group              = "{", [ member, { ",", member } ], "}" ;
member             = format_type, identifier ;
dimensions         = extent, { ",", extent } ;
extent             = positive_integer | declared_compile_time_parameter ;
```

A group directly following a type name uses the `Wildcard` format constructor.
A group inside an array suffix likewise uses the `Wildcard` constructor and is
its element format. Ordinary named types, including template type parameters,
can be followed by array extents: `int[10]`, `Element[X,Y]`, or `Row[]`.
The grammar shows recursive composition; semantic rules below still apply.
Qualified type names and the normal prefix attributes remain available. A `&`
follows the completed format in a parameter declaration; it is not a member of
an array dimension list or part of the generated element structure.

For example:

```voidscript
Wildcard{int A, float B} value = {10, 20.0f};
Wildcard[{int A, float B}] values = [{10, 20.0f}, {30, 40.0f}];
```

The first format produces one synthetic value type with an int field A and a
float field B. The second produces a flat array of that synthetic element type.
Every member stored inside a group requires a name after its complete type.
This includes scalar, Wildcard, nested group and array-valued members. Empty
`Wildcard{}` remains a valid empty group. Member names must be unique within
their immediate group; the same name can occur in different nested groups.
An unnamed stored member is an error: **Group member requires a name after its
type.** Numeric/ordinal member access such as `value.0` is unsupported. Declaration
ordinals remain metadata for layout and initialization, not source access names.
Synthetic types are compiler-generated identities, not new user declarations
inserted into or rewritten over the saved source.

### Optional name directly inside an array format

The group immediately following `[` is the sole group-naming special case:
its name may be omitted. An array index already selects that element. If a name
is supplied after the group's closing brace and before `]` (or before the comma
introducing dimensions), it declares a real named group field within the element.
It is not a type alias, comment, implementation name or optional access alias.

```voidscript
Wildcard[{int X, int Y}] plain = [{10,20}];
Wildcard[{int X, int Y} Element] named = [{{10,20}}];
Wildcard[{int X, int Y} Element,4] fixed;

plain[i].X
named[i].Element.X
fixed[i].Element.Y
```

The named form is structurally equivalent to an array whose element is
`Wildcard{Wildcard{int X,int Y} Element}`. It has a generated wrapper group with
one field `Element`; the inner group owns X and Y. Both groups receive the normal
construction/copy/destruction behavior. Their initializers retain this extra
level: `{{10,20}}` initializes the wrapper and its named group field. There is no
implicit initializer or access flattening.

Consequently, `plain[i].Element.X` and `named[i].X` are errors. Different optional
names produce different structural types, while spelling the same wrapper
explicitly produces the same structural type. Overload matching, reflection,
source generation and VM/native layout must preserve that distinction.

Nested groups that are stored members still require names:

```voidscript
Wildcard[{int X, Wildcard{int Y,int Z} RequiredName} Element] items;
items[i].Element.RequiredName.Y

Wildcard{int X,int Y} pair;
pair.X
```

The variable name after the completed format (`items` or `pair`) is separate
from every member name. Bare group types are accepted only in the direct array
`[{...}]` position. Elsewhere a group type uses `Wildcard{...}`; statement blocks
and value initializer braces do not acquire type-declaration meaning.

### Flat arrays and type boundaries

Each array has flat element storage. Dimension lists describe its shape; they
do not generate one component field per dimension. For example `int[10,10]`
has 100 integer elements, not 100 pairs of integers. A group is required when
an element contains multiple fields.

Direct arrays of arrays are supported. Suffixes are ordered from outermost to
innermost. Dynamic rows own separate pointer/count descriptors; fixed scalar rows retain their existing inline array ABI, so they can be passed to ordinary fixed-array reference parameters;
rectangular dimensions within one suffix remain a single flat allocation.

```voidscript
int[][] ragged = [[1,2], [], [3,4,5]];
int[2][] twoRows = [[1], [2,3]];
int[][3] fixedRows = [[1], [2,3]];
int[2,3] rectangular = [[1], [2,3]];
const char16[][] folders = [u"Content/", u"Content/Standard/"];
```

`twoRows` has two independently sized rows. Each row of `fixedRows` has three
integers, with unspecified values initialized to their defaults. `rectangular`
has six flat integers. Nested array shapes participate in overload selection;
`int[][3]` and `int[][4]` are distinct parameter types. Access is `ragged[i][j]`.
Value copies recursively copy inner buffers; graph-valued elements retain their
graph lifetime rules. Destroying the outer array destroys each inner array.
Empty `[]` rows are valid. Too many fixed-size elements and missing array nesting
are rejected; rectangular and jagged initializers are not silently interchanged.

UTF-8 (`char[]`, optional `u8`) and UTF-16 (`char16[]`, optional `u`) text rows
are decoded to code units and include a trailing zero. Explicit text prefixes
must match the destination encoding. UTF-16 supplementary characters use a
surrogate pair. Source comments, formatting and literal spelling are preserved.

A group, struct or graph can contain an array-valued field and can itself be an
array element. That is a type boundary, not a direct array-of-array format:

```voidscript
struct Row
{
    int[20] values;
}

Row[10] rows;
Wildcard[{int ID, float[4] Weights}] entries;
```

Nested array storage remains separate from its outer buffer. A runtime Wildcard payload is not silently flattened into its containing array.

Nested initializer brackets organize values for one shaped array; they do not
introduce array-valued elements:

```voidscript
int[10,10] grid = [
    [1,2,3,4,5,6,7,8,9,0],
    [11,12,13,14,15,16,17,18,19,10]
];
```

This reserves 100 integers and supplies 20. Omitted scalar elements use their
default value, zero for int. Too many elements or a supplied row exceeding its
corresponding extent is an error. The current default implementation maps rows
to row-major flat storage, with the last dimension contiguous. A separately
selected implementation must declare any different layout explicitly.
For an unsized array, creation/initialization supplies its count; the two-record
`values` initializer above supplies a count of two. An unset runtime descriptor
has no assigned payload. Layout, size and validity are separate metadata.

### Recursive example

A complete named format expression is:

```voidscript
Wildcard{Wildcard[{Wildcard A,Wildcard[{int B,Wildcard C}] Inner}] Outer}
```

```text
Group
  Outer: Array
    element: Group
      A: runtime Wildcard
      Inner: Array
        element: Group
          B: int
          C: runtime Wildcard
```

The nested arrays are named fields of groups; neither array directly contains
array elements. A full variable declaration adds its own name and terminator:

```voidscript
Wildcard{Wildcard[{Wildcard A,Wildcard[{int B,Wildcard C}] Inner}] Outer} value;
value.Outer[i].Inner[j].B
```

The earlier anonymous spelling is now invalid, because Outer and Inner would be
missing. Optional names on direct array element groups do not exempt stored
array fields from the naming requirement.

Attributes remain attached to their own occurrences, including nested array
fields and their selected implementations:

```voidscript
Wildcard{
    [UseTemplate(typeof(Array))]
    Wildcard[{
        Wildcard A,
        [UseTemplate(typeof(Array))]
        Wildcard[{int B,Wildcard C} Record] Inner
    } Entry] Outer
} ValueSet;

ValueSet.Outer[i].Entry.A
ValueSet.Outer[i].Entry.Inner[j].Record.B
```

This specifies attribute placement and access paths; general `UseTemplate`
implementation dispatch remains a separate feature. The compiler retains the
complete tree, source anchors, member names/ordinals and array information.
Flattening the tree into an element count alone would lose the information
needed for access, reflection, generation and editor pins.

### Structural access and generic nodes

A complete format provides structural access without requiring a collection
implementation. Named access follows the resolved array/member chain:

```voidscript
int.Assign(values[0].A, 42);
// Array -> element group -> mutable int member.

// Array -> element group -> array field -> float element.
entries[0].Weights[2]
```

The compiler must preserve actual storage references, readonly qualifications
and type identity along the chain. Reading or writing through a temporary copy
must not be substituted for an explicitly referenced location.

A node can constrain an input by structure and bind members independently:

```voidscript
asm AddElement(in Wildcard[{Wildcard A, Wildcard B}]& ArrayOfKV);
```

This signature describes an array of groups with members A and B. Each member's
Wildcard matches independently; concrete types can specialize the node, while
runtime-determined members retain runtime Wildcard metadata/storage. A valid
runtime binding is distinct from an unknown or misspelled type name, which is
an error. A declaration-only ASM signature is shown here to specify the format;
its executable implementation still needs a body under the normal node rules.

An ASM author is responsible for allocation, copies, resizing, aliases and
lifetimes. Structural typing and const/reference checks do not prove memory
safety and do not require a storage-capability interface. This format revision
does not add VASM instructions or change `new`/`free` failure behavior.

### Template selection and storage context

`UseTemplate` selects a storage/value implementation, its functions, lifecycle
and additional context around a resolved format. Array field/local selection is
implemented; group/Dictionary and nested member selection below remain design syntax:

```voidscript
[UseTemplate(typeof(Array))]
int[10,10] data = [
    [1,2,3,4,5,6,7,8,9,0],
    [11,12,13,14,15,16,17,18,19,10]
];

[UseTemplate(typeof(Set))]
Wildcard{int A,int B} pair = {10,20};

[UseTemplate(typeof(Dictionary))]
Wildcard[{int A,int B}] entries = [{1,20},{2,10}];
```

The unadorned format remains a valid value/storage format, with compiler-provided
structural access. It does not automatically provide Add/Remove/Resize or other
collection methods. `Set` and `Dictionary` are selected implementation names;
the braces themselves do not enforce uniqueness or key lookup behavior.

Template parameters have independent identities. `Wildcard Name` declares a type
parameter; `graph Name`, `struct Name`, `enum Name` and `interface Name` constrain
its category. `const uint Name` (or another integer type) declares a compile-time
integer parameter. Argument counts, kinds, category constraints and integer
ranges are checked. Arguments may themselves be closed template types:

```voidscript
struct Pair<Wildcard A, Wildcard B>
{
    A Key;
    B Value;
}

struct Counted<const uint N>
{
    int Count = N;
}
```

A bare runtime `Wildcard` remains a valid type argument. It does not implicitly
refer to the first template parameter. Concrete specializations are generated
in a compilation snapshot; the original source tokens and layout are unchanged.
Different dimensions captured by constructors do not produce different `Array<T>`
graph types. An omitted trailing unconstrained `Wildcard` type argument defaults
to the runtime Wildcard type. Thus `Array<>` (or bare `Array`) means
`Array<Wildcard>`; it stores a Wildcard wrapper for each element, including its
runtime type and owning lifetime handling.

The native generator emits the standard Array implementation as one C++ primary
template, `template<typename Element = Wildcard> struct Array`, with a templated
buffer constructor for each length. Concrete element types share that body;
they retain separate reflected type descriptors. The runtime Wildcard fallback
is emitted even when no source field explicitly uses it. Types injected only
at runtime use this fallback and the Wildcard copy/destruction hooks. Other
closed source templates currently emit named C++ explicit specializations.

### Array implementation and constructor capture

The standard Array graph owns explicit Data, Size and Capacity fields. Its
`const Element[]` extension describes a compile-time constructor buffer; it does
not inject storage or run hidden copy/destruction code.

```voidscript
[ArrayStorage(Data, Size)]
graph Array<Wildcard Element> : const Element[]
{
private:
    MemoryAddress Data;
    ulong Size;
    ulong Capacity;
public:
    // Bodies are implemented in Content/Standard/Standard.VoidScript.
    asm Make();
    asm Make(in const Element[count]& compTimeBuffer);
    asm Copy(in const Array<Element>& source);
    asm Destroy();
}
```

Make() starts empty (Size 0), reserving at least four elements and approximately
64 bytes for small element types. Make(buffer) allocates Capacity >= buffer.Count
and copy-constructs each supplied element, publishing Size after each successful
copy. Copy(source) owns an independent allocation, preserves source capacity and
copies its live elements; self-copy does nothing. Destroy calls the element
destructor for [0, Size), frees Data, and clears all three fields. Spare capacity
contains uninitialized storage, not constructed objects.

Array calls real type members: `Element.Copy(destination, source)`,
`Element.Destroy(value)` and `Element.SizeOf(out ulong)`. There is no synthetic
`Value` member, ElementAt helper, or name-based interception. Struct/Wildcard
lifecycle declarations are compiler-generated when absent; graph Make, Copy and
Destroy resolve to the graph's declared nodes. Graph Copy uses the destination
as its receiver: `destination.Copy(source)`. Raw ASM supplies that receiver as
the first argument; high-level instance calls fill it automatically. User
overloads are selected by their actual signatures and are also honored by the
shared native Array template.

ASM can explicitly pass typed storage as `Type[addressRegister]` in a call,
for example `call Element.Copy, Element[r8], Element[r7];`. This means a typed
reference at that byte address, not an array count. The validator resolves the
type and exact callable signature; the VM/native backend check the address and
alignment. Address calculation uses ordinary SizeOf, multiply and add. The raw
`copy` instruction retains memcpy semantics; Array uses it only to transfer
ownership between storage locations whose old lifetimes are then abandoned.

Array's private InitializeElement and StoreElement are ordinary declared source
nodes. They copy a default local value into a slot, preserving struct field
defaults and null graph defaults. Spare capacity is zeroed storage, not live
values. Wildcard keeps its owned metadata and nullable data slot in stable
storage: relocating its wrapper does not leave pointers into an old buffer.
Struct/enum payloads remain owned; graph payloads remain shared references.

Both declarations below produce the same implementation with 512 live floats:

```voidscript
Array<float> first = float[16,32];
[UseTemplate(typeof(Array))] float[16,32] second;
```

`[ArrayStorage(dataField, sizeField)]` explicitly associates indexing with existing
MemoryAddress/ulong fields. It supplies no lifetime code. `array[index]` projects
that buffer with bounds checks; `array.Count` aliases the declared size field.
There is no generated `self` field, automatic base clone, or pre-Make buffer copy.
Custom array-literal implementations may capture dimensions without selecting
ArrayStorage or storing any element buffer.

Constructor shape captures reuse compile-time exec-array extent binding:

```voidscript
node Make(in const Element[countX,countY] compTimeBuffer) {}
node Make(in const Element[count] compTimeBuffer) {}
```

Capture names are arbitrary and immutable compiler-bound integer constants.
The first form captures dimensions in order. The second captures the flat product
(`16 * 32` here). Exact rank is preferred to the flattened fallback; fixed numeric
extent matches are more specific than named captures. Repeated names must bind
the same value. Equally specific matches are ambiguous and rejected. The compiler
never guesses an implementation or constructor from its name alone.

Attribute-selected declarations can supply normal array initializers. Initializer
rows retain the declared shape and are flattened in row-major order. Missing
values receive defaults: scalars zero/false, structs their recursive field
defaults, graph references null without calling Make, and runtime Wildcards unset.
Interface and abstract category element storage is rejected. Extent products and
allocation sizes are checked for overflow. `Array<Element>` without a buffer
initializer is an ordinary unset/null graph field.

Template-created arrays are also supported in high-level `local { ... }` blocks.
Their owned buffers are initialized per invocation, retained while execution is
suspended, and released when the invocation completes or fails. Returning or
escaping a local graph still requires explicit graph ownership operations; a raw
register address does not extend its lifetime. No new VASM instruction is added.

A compile-time-known type is substituted before lowering. If a valid parameter
requires a runtime-determined type, an erased runtime representation is generated
instead of guessing a concrete type. Runtime Wildcard itself may be a resolved
template argument. Concrete scalar/struct/enum fields use concrete layouts;
only genuinely runtime-erased fields need runtime Wildcard storage. Knowing a
graph's type at compile time does not construct its instance: Make and lifetime
handling still execute at runtime.

The implementation selection is part of the resolved binding/type context and
must survive calls to structurally generic nodes; it must not be discarded as
editor-only metadata. Selection and matching must be deterministic and validate
the chosen implementation's parameters. Extents, record fields and ownership
must not be guessed from a class name. A template's native/GPU compatibility is
checked for the chosen target rather than silently selecting another template.

Type information must describe the recursive format, concrete/runtime binding,
member offsets, element stride, dimensions, payload size/alignment and storage
context. Direct GPU upload requires a compatible concrete packed layout; pointer
and runtime-Wildcard representations require explicit packing or a supported
erased layout. Resource kind, rank, alignment and vector-component limits belong
to the target/pipeline capability rules. No automatic GPU binding is implemented
by this specification update.

### Standard Array nodes

`Array<Element>` includes the general operations from Unreal Blueprint arrays
([reference](https://dev.epicgames.com/documentation/unreal-engine/array-nodes?application_version=4.27)).
Filter Array is intentionally omitted: filtering by a runtime class is a separate API.

| Node | Pins / behavior |
| --- | --- |
| `AddItem` | `in const Element& item, out ulong index`; appends a copy. |
| `InsertItem` | `in const Element& item, in ulong index`; shifts following entries. Index may equal Length. |
| `Get` | `in ulong index, out Element value`; copies to the output, including user graph Copy. |
| `SetArrayElem` | `in ulong index, in const Element& item, in bool sizeToFit = false`; replaces a value, optionally grows. |
| `RemoveIndex` | `in ulong index, out bool removed`; preserves order; false for an absent index. |
| `RemoveItem` | `in const Element& item, out bool removed`; removes all matches, preserving order. |
| `Clear` | Destroys all live entries, retains capacity. |
| `Resize` | `in ulong count`; constructs defaults or destroys truncated entries. Graph defaults are null. |
| `FindItem` | `in const Element& item, out long index`; first match or -1. |
| `ContainsItem` | `in const Element& item, out bool found`. |
| `Length` | `out ulong value`; same result as GetCount. |
| `LastIndex` | `out long index`; -1 when empty. |
| `IsValidIndex` | `in ulong index, out bool valid`. |
| `Reserve` | `in ulong minimumCapacity`; preserves existing values and graph identities. |

Queries are pure; mutations have normal implicit execute/then pins. Invalid
Get indices and Insert indices above Length trap, matching checked indexing.
SetArrayElem with index >= Length and sizeToFit=false returns without changing
storage, values, Size or Capacity, and without copying/capturing the item.
Growth doubles capacity (at least four entries); reserve/shift operations move
existing entries without invoking user graph Copy. Inputs may alias an entry,
including during insertion, reallocation, replacement or removal. RemoveItem
first records matches in a temporary byte-per-entry mask, then compacts once.

Search/removal call `Element.Equles(A, B, out value)` after substituting Element.
The compiler supplies a default when needed: numeric values compare numerically,
graphs compare shared identity (invalid handles compare as null), and structs
compare fields recursively. Nested fields also honor their own Equles override.
A source override uses the signature:

```voidscript
struct Point { int X; float Y; }
library Point
{
    asm Equles(in const Point& A, in const Point& B, out bool value) pure
    {
        load r0, A.X;
        load r1, B.X;
        equal r2, r0, r1;
        store r2, value;
        ret;
    }
}
```

This keeps plain structs data-only. The type and its callable library have
distinct reflection identities. The interpreter and native Array template both
use this override. Runtime-injected Wildcard payloads can supply the optional
`WildcardValue::RuntimeTypeInfo::Equals` hook; nontrivial erased values require
that hook rather than an unsafe byte comparison. Runtime scalar Wildcards use
numeric equality; different contained types compare unequal.

## Structured control-flow analysis

`Core/ASM/ControlFlow.h` provides `AssemblyControlFlow::Analyze(program)` on an
immutable, lowered VASM function after link/preprocessor expansion. It builds
basic blocks, predecessor/successor edges, dominators and postdominators, branch
merges and natural loops. Loop metadata includes nesting, latches, exit edges,
continue edges and conservative pre-test/post-test/counted-loop classification.
Counted loops retain the initialization, comparison, update instruction and
induction register; invariant parameter loads are recognized, while mutable or
aliased bounds, extra updates and updates inside nested loops are rejected.
No loop syntax or new instruction is added to VASM.

The C++ generator uses these proofs by default (`StructureControlFlow = true`)
to emit structured `if` / `else` and `while (true)` with break/continue. Predicate
calculations and register assignments keep their execution order and final
values. A counted loop is currently emitted in this canonical while form too;
its count/induction metadata is available to future shader or higher-level
backends without prematurely deleting observable register writes.

Empty branch arms are omitted after their emitted regions are checked. An empty
false arm produces no else; an empty true arm inverts the condition. If both
arms are empty, condition evaluation is retained without an empty selection.
This removes jump-trampoline formatting noise without moving computations,
assignments or lifecycle operations between paths. AddItem has a dedicated
raw/optimized/native branch matrix in `Tests/ArrayAddItem/Run.cmd`.

Emission is transactional: irreducible flow, escaping label callbacks, multiple
entry points, unsupported regions or an analysis budget failure retain the
existing C++ jumps. The analysis reports irreducible blocks and missing terminal
returns explicitly. No guessed program-counter dispatch or silent HLSL fallback
is introduced. This is the shared control-flow foundation; HLSL generation and
its type/resource restrictions remain separate work.

Execution parity is checked by `Tests/ExecutionParity/Run.cmd`: full block traces,
completed outputs, global side effects and trap paths are compared between raw
VASM, optimized VASM, flat native C++ and structured native C++, under both `/Od`
and `/O2`. Intentional source fallthrough remains valid; generated labels never
imply a return. A reachable end without ret/jump/trap is rejected by native
emission as well as optimized lowering.

For explicit exec signatures, a single declared input entry is honored even when
its label is not first in source order. Generic VM callers may choose a declared
input with `InvokeEntry` / `InvokeGraphEntry`. Multiple explicit inputs require
such a selection; C++ rejects them until per-entry native lowering exists,
instead of silently running the first body. Assembly-call entry selection is
also preserved when forwarding to the module interpreter.

The snapshot exposes `Describe()` and dominance queries. Analysis storage is
bounded to 4,096 real blocks by default and uses compact bit matrices; it never
stores stale block indices on a mutable AssemblyProgram. C++ generation reports
structured branch/loop counts and functions that retained their original flow.

## Runtime type metadata: VE_TypeInfo

`Core/Reflection/VE_TypeInfo.h` defines a standalone immutable runtime descriptor.
The compiler's `TypeInfo::Kind` aliases the same kind enum. The compiler model
continues to own tokens, source anchors and resolution state; those editor objects
are not copied into runtime descriptors.

The C++ generator mirrors its resolved module into static `VE_TypeInfo` objects
and a `VoidScriptGenerated::vs_reflection` table. Lookup is by type name or stable
structural ID. Libraries and namespace/global callable scopes use `FindScope` so
a scope and a value type may share a name without sharing an identity.

Descriptors currently preserve type kind, storage size/alignment when known,
graph payload size/alignment separately, fields, access, defaults, attributes,
array element/dimensions, group fields, semantic extensions and emitted node
signatures. Node parameters retain direction and const/reference qualifiers.
Closed template graphs expose their semantic specialization spelling. Compiler
literal extensions have the `CompilerLiteral` qualifier; it is distinct from
runtime `Const` and does not create a reflected storage field.

Generated field offsets use C++ `offsetof`; sizes/alignment use `sizeof`/`alignof`
of the emitted representation. No offsets are invented for globals or removed
payload definitions. Check `LayoutKnown`, `PayloadLayoutKnown` and `HasOffset`
before using layout data. Extensions describe semantics, not native base offsets.

Callable descriptors include an address of an exact typed function-pointer object
and its size. This is not a function-pointer-to-void-pointer cast or a universal
invocation ABI. Event declarations retain their pin metadata and have no native
body handle. Full optimization reflects the native functions it retains, while
preserving event declarations. Generic templates are reflected after concrete
specialization rather than as executable runtime templates.

```cpp
const VE_TypeInfo* type = VoidScriptGenerated::vs_reflection.Find("Counter");
const VE_TypeInfo::Field* field = type ? type->FindField("value") : nullptr;
const VE_TypeInfo::Node* node = type ? type->FindNode("Read") : nullptr;
```

`VE_RuntimeObject<Data>` stores the chosen representation by value:

```cpp
template<typename Data>
struct VE_RuntimeObject
{
    VE_TypeInfo __TypeInfo{};
    Data __Data{};
};

template<typename Data>
struct VE_Struct
{
    Data __this{};
};

template<typename Data>
struct VE_Graph
{
    struct Sharded
    {
        uint64_t RefCount = 0;
        Data __this{};
    };
    Sharded** __Sharded = nullptr;
};

template<typename Data>
struct VE_Wildcard
{
    Data** __this = nullptr;
};
```

`VE_RuntimeObject<VE_Struct<MyData>>` embeds a value; copying it follows MyData's
normal C++ value semantics. `VE_RuntimeObject<VE_Graph<MyData>>` holds a shared-block
pointer slot. `VE_RuntimeObject<VE_Wildcard<void>>` holds an erased nullable data
slot. The runtime object itself adds no pointer indirection. A raw erased address
can instead use `VE_RuntimeObject<void*>`; by-value `void` is not a valid payload.
The nested Sharded type uses its graph's Data parameter, avoiding a shadowing
nested template. Its RefCount uses the language ulong's 64-bit representation.

These are layout definitions, not an automatic ownership policy. Copying a graph
or Wildcard wrapper currently copies its slot address; it does not increment a
counter, allocate, deep-copy, destroy or free the payload. The stable slot and its
pointed-to storage must remain alive while referenced. Descriptor views borrow
module/registry storage. Registry management and lifetime operations are separate
layers; the emitted module table is currently a lookup snapshot.

This first mirror does not yet replace Wildcard's existing runtime type record,
change graph allocation/control layout, or introduce a VM reflection instruction.
Property/enum-specific views, native reflection adaptation, and lifecycle/control
integration can build on this descriptor without changing source parsing.

### Generated graph classes and receiver ABI

The C++ backend emits a source-named graph handle with nested payload storage:

```cpp
struct Counter
{
    struct Data { int value; };
    VE_RuntimeObject<VE_Graph<Data>> __Object;
    static const VE_TypeInfo& GetTypeInfo();
    static const VE_VTable& GetVTable();
    VE_EventTable& GetEvents();
    void Make(int in_amount);
    void Tick(int in_amount);
    void Copy(const Counter& in_source);
    void Destroy();
    // C++ constructors, copy/move operations and destructor are also generated.
};
```

Source graph functions are ordinary instance methods implemented inside the
handle struct. They access source fields through the shared payload. Graph/native
class extensions become bases of the nested Data; interface extensions contribute
event contracts rather than native payload subobjects. `NativeCppHeader("...")`
can supply a native base's header without an engine path in the language. This
does not register Flax scripts or create native engine virtual overrides.

C++ constructors call the corresponding Make overload. A zero-argument constructor
calls Make() when available; otherwise the handle starts null. Generated
VoidScript fields explicitly use the internal null constructor, preserving the
language's explicit construction rule. Make creates shared storage with RefCount
1 before running source code. C++ scope exit releases its owning handle. A public
Destroy call detaches that handle; user Destroy runs only on the final 1 -> 0
transition. Payload field destructors then perform their normal C++ cleanup.

C++ copying uses `Copy(in const GraphName& source)` when that signature is
available. Missing/incompatible source Copy disables native copy construction and
assignment. Copy initializes a fresh payload and runs user Copy rather than
silently cloning fields. Moves transfer the existing handle and null the source.
Raw VE_RuntimeObject copies remain borrowed transport views. Automatic source
Copy insertion for graph value inputs is still separate lowering work.

Structs, graphs and interface declarations expose GetTypeInfo(), returning the
same immutable descriptor stored in the generated module registry. Graph
instances also carry their concrete type descriptor in __Object.

### Event vtables

Nodes and ASM are ordinary functions. Events are nullable function pointers with
no body. A graph/interface descriptor's VTable describes its event contracts;
struct descriptors have no vtable. Every constructed graph has a separate event
binding table in its shared control block, so aliases see the same bindings.
Interfaces describe required slots and do not allocate graph payload storage.

GetVTable() exposes the type schema; GetEvents() accesses a live graph's bindings.
Inherited graph/interface events are collected before the type's own events.
Diamond-inherited declarations are deduplicated by declaring contract and event.
Overloads and identically named events in different contracts remain distinct.
Ordinary methods do not become slots or implicit overrides.

```cpp
auto& events = receiver.GetEvents();
auto slot = events.Find(IAction::GetTypeInfo(), "Run");
auto* handler = Worker::GetTypeInfo().FindNode("Handle");
events.Bind(slot, *handler, worker);
events.Invoke(slot, argumentAddresses, argumentCount);
events.Unbind(slot);
```

Binding validates the parameter type identities, directions, const/reference
qualifiers and async flags. Native graph bindings additionally check the receiver
type. Retained synchronous node/ASM bodies have generated NativeInvoke adapters;
lifecycle functions and async functions do not receive ordinary event adapters.
Library functions can bind without a graph receiver. Custom host/VM targets can
supply the same callback ABI with an explicit signature descriptor and context.
No function pointer is cast to a data pointer, and no new VASM instruction is
introduced.

Invocation uses a cached slot index and typed storage addresses, with no lookup or
allocation. Unbound slots, invalid argument counts, null argument storage and
expired native graph targets return false. Raw argument addresses must match the
already-bound signature. Native callbacks borrow their target's stable slot and
do not retain it; moving its C++ handle preserves the target, while Destroy/Make
replacement invalidates that old binding. Bindings cannot outlive their module.
Source-level event assignment/call lowering and first-class interface handles
remain separate work; this API supplies the runtime table and binding operations.

## Nodes

Nodes format is defined as:

```
<optional:[Attribute]> <node|event|macro|asm> <name>(<optional:[Attribute]> <in|out> <optional:const> <format-type><optional:&> <paramname><optional: = defaultvalue>, ...) <optional: const> <optional: pure>
```

### const

`const` on a value or parameter makes access through that declaration readonly.
It does not specify whether storage is a copy or a reference, does not remove
runtime storage, and does not imply compile-time evaluation. `&` independently
selects reference semantics; see [parameter flow and storage](#parameter-flow-and-storage).

The trailing function qualifier `const` is a separate restriction: the function
must not write graph, struct or global state through its execution context.
Full compiler enforcement of that function-level restriction remains incomplete.
This implementation limitation does not make parameter `const` an optional hint.

### pure

The `pure` modifier marks a function as pure:
- it does not execute by itself
- implicit `in exec` and `out exec then` are stripped
- it cannot modify variables

`pure` functions are limited by design.

`pure` may be applied to macro nodes, but macros marked as pure cant have exec type as in or out.

### Node Types

- **macro** — copy/paste graph expansion
- **event** — function pointer with no body
- **node** — normal function
- **asm** — Void Assembly core node

### Recursive Functions

Recursive functions are not allowed.

VoidScript does not have traditional stack frames due to WASM,GPU targets and VoidScript being non linear scripting lang.

Recursion may only exist in external/native calls.

### Parameters

Parameter syntax is:

```text
[attributes] in|out [const] FormatType[&] name [= default]
```

The order is direction, optional `const`, complete format type, optional `&`,
parameter name, and optional default. FormatType includes the recursive array/group
format described above; `[&]` in this grammar denotes an optional reference marker. Defaults may be declared for inputs
or outputs; they do not change flow, mutability or passing mode.

Formats preserve the const/reference requirements of their resolved storage.
The scalar table below does not redefine array/group layout or ownership. Graph-handle ownership and native
pointer representation are also separate from these parameter access rules; see
[graph parameters and ownership](#graph-parameters-handles-versus-references).

#### Parameter flow and storage

The three parts of a parameter declaration are independent:

- `in` / `out` describe data flow and constrain which bindings are valid.
- `const` restricts writes through this parameter.
- `&` selects an alias to existing storage; without `&`, the parameter is a value.

Using bool as the example, with the same rules applying to other value types:

| Parameter | Meaning inside the node | Caller-visible effect |
|---|---|---|
| `in const bool& value` | Readonly reference to the input's storage. | The node cannot write through it. |
| `in const bool value` | Readonly local copy of the input. It is not a reference. | The caller's value is unaffected. |
| `in bool value` | Writable local copy of the input. | Local writes do not modify the caller. |
| `in bool& value` | Writable reference to the caller's storage. | Writes are immediately visible through the alias. |
| `out const bool& value` | Reference result exposing readonly storage. | Produces a readonly reference, not permission to overwrite its referent. |
| `out const bool value` | Reserved/rejected ordinary output form in this design revision. | No implicit compile-time interpretation is defined. |
| `out bool value` | Writable value result; see the provisional copy-back rule below. | Supplies a result to the output connection. |
| `out bool& value` | Writable output reference to external storage. | Writes update that storage directly. |

Readonly means access through the declaration, not global immutability of the
underlying object. Other valid mutable aliases may change storage observed by a
`const T&`. A readonly **copy** has its own storage and does not observe such writes.

#### Copying literals and binding references

`const bool&`, `const bool`, `bool`, and `bool&` mean readonly reference, readonly
copy, writable copy, and writable reference respectively. Flow direction further
restricts their use; it does not erase `const` or `&`.

A readonly literal may be copied into a writable value. That does not grant
write access to the original literal. A mutable `T&` cannot bind to a literal,
readonly storage or a readonly reference. Any temporary storage used for a
readonly input reference must have a lifetime valid for the call.

An `out const T&` must refer to storage whose lifetime remains valid for the
consumer. A node cannot expose a dangling reference to its temporary/local copy.
Producing the reference binding and writing the referred-to value are different
operations; `const` forbids the latter through that reference.

`out const T` is normally not a useful writable result. Initialization-only or
compile-time outputs need a separately specified mechanism. Until one is defined,
this spelling is reserved for ordinary high-level outputs rather than being
silently treated as mutable or as compile-time evaluation.

#### Value output versus explicit output reference

The current interpreter's working rule for `out T` is a writable local result
copied back when the invocation completes. `out T&` aliases external storage,
so writes are visible immediately. Async suspension is not completion and does
not itself publish a value output.

**Open design decision:** whether source-level `out T` should ever be promoted
automatically to `out T&` remains unresolved. The existing copy-back behavior is
the provisional baseline, not a claim that this decision has been finalized.
Any promotion must account for aliases, execution order and async visibility.

A C++ backend may use a hidden native reference to transport a value result.
That ABI choice must preserve the chosen source semantics; it must not silently
turn a value output into an immediately observable alias. Explicit `&` remains
the source spelling for reference semantics.

#### Enforcement status

The declarations above record the language intent. They do not claim complete
implementation in every backend. Parsing records direction, constness and
reference flags separately. The current native interpreter uses input copies,
reference aliases and completion-time copy-back for value outputs; readonly
storage checks exist in the validator/runtime.

Full high-level enforcement still needs consistent checks for mutable-reference
binding, writes through const aliases, reference-result lifetime, output validity,
and the reserved `out const T` form. General reference-result binding is not yet
complete. Native C++ reflection must preserve the actual C++ signature and cannot
discard native const/reference requirements to satisfy a graph connection.

Example:

```text
node Inspect(in const bool& source, out bool result)
node Edit(in bool& target)
node Compute(in bool source, out bool result)
```

`Inspect` reads shared storage, `Edit` mutates shared storage, and `Compute` may
modify its local input copy. These declarations describe interfaces only.

### Node Execution Context

Non-pure nodes implicitly have:
- `in exec execute`
- `out exec then`

When used inside a graph, nodes also implicitly receive:
- `in graph self`

If a node is called outside of a graph context, the target graph must be explicitly specified, even if the node is pure.

## Node Body

Only **`node`** types may declare local variables using a `local {}` block.

**`macro`** types **must not** contain `local {}` blocks.

This restriction exists because macros are expanded inline and do not own storage. Any state created inside a macro must be explicitly constructed in the parent node scope.

### Local Variables (node only)

Nodes may declare local variables using a `local` block.

```
local
{
    <optional:[Attribute]> <type> <name> = <default>
}
```

Rules:
- Default values are **mandatory**
- Local variables are owned by the node instance
- Local variables persist for the lifetime of the node execution context

### State Creation Inside Macros

Macros **cannot** declare local variables.

To create state inside a macro, use `<type>.Make()` explicitly.

```
<optional:[Attribute]> node localVar = <type>.Make();
```

This creates a state variable in the **parent node scope**, not inside the macro.

This behavior is required due to how macros are expanded and how storage ownership works.

### Summary

- **node**
  - May declare `local {}` blocks
  - May call `<type>.Make()`

- **macro**
  - Must NOT declare `local {}`
  - May ONLY create state via `<type>.Make()`


## Calling a Node

Calls create placements. A named placement exposes output pins:

```cpp
node sum = int.Add(a, b);
int.Assign(target, sum.value);
```

Unnamed calls are valid when no output name is needed. A pure call with one
usable output can be nested directly, or explicitly select its output:

```cpp
int.Assign(target, int.Add(a, b));
Branch(execute, bool.And(bool.Not(broken), int.LessThenEqual(index, last)))
{
    true: { /* connected true body */ }
    false: { /* connected false body */ }
}
```

Required inputs must be supplied; declared defaults allow omissions. Unused
outputs can be discarded. The low-level `call` form supplies every data argument
in declaration order and uses `_` to discard an output. A graph method requires
a receiver; calls inside the declaring graph can use its current receiver.

Pure nodes have no implicit execution pins. Their value dependencies determine
evaluation order; reordering must preserve dependencies and observable reads.
Non-pure calls with implicit execute/then are connected in source statement
order. `=` introduces a field, local or named placement; assignment/arithmetic
operator expressions are deferred. Use explicit nodes such as `int.Assign` and
`int.Add` instead.

## Execution Flow (exec)

Exec is a connection, not a stored scalar value. A non-pure declaration with no
exec parameters receives implicit `in exec execute` and `out exec then`. If an
ASM or macro declares any exec pin, its explicit signature replaces both
defaults and must provide at least one input and output. Pure declarations have
no implicit exec. No extra `then` or `finally` output is inferred.

```cpp
asm Sequence(in exec execute, out exec[Count] then)
{
execute:
    #for then.Count,i
    #coppy link then[i];
    #end
    ret;
}
```

`Count` is a compile-time extent. For example `then 0:` and `then 1:` callback
scopes instantiate two outputs, with a concrete preprocessor expansion before
instruction validation/optimization. It is not a dynamic array of exec values.
Each callback belongs to the corresponding declared output. Explicit exec
inputs are connected by their argument/entry names; multiple incoming edges can
merge at an exec input.

```cpp
Sequence(execute)
{
    then 0: { First(); }
    then 1: { Second(); }
}
```

Sequence links callbacks in order. Branch selects only its matching callback.
Reaching the end of a callback continues according to the containing node's
declared execution; it does not invent an arbitrary merge or jump to an earlier
entry. `return;` exits the current node. `goto placement.execute;` explicitly
connects to an exec entry; `goto Output;` transfers to an enclosing output.
These high-level connections must be bound before lowering. At VASM level,
`jump` transfers, `link` inserts with a continuation, and `ret` ends its current
node/link context. Labels cannot be selected as data values or called through
registers.

Saved scopes remain part of the source. Editor projection may hide braces or
gray fixed callback labels without changing their meaning or stored text.


## Native Void Assembly execution

The standalone C++ interpreter supports per-instance registers, native/assembly calls, typed storage and resumable async execution. LLMLink exposes assembly.execute and assembly.resume. See [interpreter API and validation](Tests/Interpreter.md).

Fixed VASM operand contracts and the parse/resolve/validate pipeline are documented in [instruction validation](Tests/InstructionValidation.md). Historical branch-based output is archived as regression text; the maintained HL-Tetris uses the fixed ISA.

## Automatic C++ external binding

Native externals are matched against compiler-generated VE_Reflect bridges at
link time. A unique compatible signature is required; failures report a source
error and candidate signatures. External attributes may select a qualified native
name or a conventional C++ signature, while ABI validation remains mandatory.
VoidScript nodes implement conversions explicitly around raw external calls.
See [native binding rules and examples](Tests/CallBindings.md#native-c).

## Logical namespaces and imports

Namespace and Using are compiler-interpreted attributes. They do not change the
saved declaration spelling or require namespace blocks.

    [Namespace("FlaxEngine")]
    struct Rectangle { }

    [Namespace("FlaxEngine")]
    library Rectangle
    {
        [External("C++", "Rectangle::Rectangle(float,float,float,float) -> Rectangle [cc=1]")]
        event Make(in float x, in float y, in float width, in float height, out FlaxEngine.Rectangle value);
    }

    [Using("FlaxEngine")]
    graph Example
    {
        node Draw()
        {
            node rect = Rectangle.Make(0.0f, 0.0f, 100.0f, 40.0f);
        }
    }

Namespace assigns an absolute dotted prefix to the decorated container.
Namespace("") explicitly selects the global namespace. Unannotated members
inherit their container path. A type and its API library may share a logical
name; type lookup selects the type, and function lookup selects its nodes.

Using imports apply to the graph/node and its nested declarations, never to
unrelated graphs. Repeat Using for multiple namespaces. Existing fully qualified
names are authoritative; lexical scopes precede global and imported names.
Ambiguous imported overloads/types require qualification. Namespace/Using strings
must be valid dotted identifiers. Attributes remain preserved in the source.

Native generation accepts an explicit SourceFiles/include list plus
CPPGlobalDefaultNamespaceOverride. Only C++ declarations in the global namespace
receive the override. Existing C++ namespaces keep their own names. For example,
global Rectangle maps to FlaxEngine.Rectangle while ThirdParty::Sample maps to
ThirdParty.Sample. Original C++ signatures remain the native link identity.

## Generic screen frontend

The reusable high-level Tetris library now has a playable companion frontend:
[setup and controls](Content/Examples/HL-Tetris-Screen.md). The screen host is
native C++; its generic ScreenHost.h interface is automatically reflected and
bound through the existing native catalogue. The interpreter composes optional
ApplicationLibraryPath source with its main file, retaining that application's
data and exported functions. Standard default libraries remain demand-driven
but retain their global storage. No Tetris-specific interpreter API is needed.

## Dockable VoidScript UI

Tools -> **VoidScript: Open Dockable UI Window** runs
`Content/VE_UILayer/EditorWindow.VoidScript` through the generic interpreter.
`VEEditorDockWindow` is the C++ model, automatically reflected as
`FlaxEngine.EditorWindow`. The managed `EditorDockHost` supplies Flax's docking
shell and calls `VEEditorWindowBridge` for Draw, Update, size and close events.
UI behavior and Render2D calls remain in VoidScript.

Call `ShowDocked()` or `ShowFloating()` from source. Updates run independently of
play mode. Saved source edits replace callbacks while retaining the window and
its instance state. **VoidScript: Close UI Window** tears down the current UI
program. The existing **Open UI Window** action still opens a native OS window.

Run `Tests/EditorDock/RunHost.ps1` for the real editor integration check. It covers
creation, drawing, update, float/redock, saved-edit callback replacement, cleanup
and stale handles. The old UI prototype is archived under
`Tests/Reference/Legacy/UILayer`; it is not built or loaded.

Build outputs, logs, test binaries and local reflection caches are ignored by Git.
Keep `Source/VoidScript/Host/Generated` binding sources: they bootstrap the native
catalogue and are required for an initial build. Reference backups are retained.
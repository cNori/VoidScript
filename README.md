# VoidScript Language Specification

Version: 0.3

Parameter, literal-storage and graph-ownership clarification: 2026-12-07.

## Overview

VoidScript is a compiled language.

The compiler emits:
- native assembly (ASM)
- WebAssembly (WASM)
- Void Assembly bytecode (VASM)

## Void Assembly

Void Assembly (VASM) is an intermediate format that maps well to native assembly, WebAssembly, and Void Assembly bytecode.

Due to limitations of WebAssembly and low-level targets, VASM contains a custom instruction set.

### About Void Assembly

As mentioned above, due to platform limitations, Void Assembly uses a custom instruction set.

The instruction style is inspired by IC10 chip instructions from the game *Stationeers*.

### Instructions and Format
reg* = r0..99 <br>
valuetype* = `const int | const bool | const float | const enum | reg`

| Op 			| Arg1 				| Arg2 			| Arg3 								| Description 																											|
|---------------|-------------------|---------------|-----------------------------------|-----------------------------------------------------------------------------------------------------------------------|
| **add** 		| out reg 			| in valuetype 	| in valuetype 						| Arithmetic addition																									|
| **sub** 		| out reg 			| in valuetype 	| in valuetype 						| Arithmetic subtraction 																								|
| **div** 		| out reg 			| in valuetype 	| in valuetype 						| Arithmetic division 																									|
| **mul** 		| out reg 			| in valuetype 	| in valuetype 						| Arithmetic multiplication 																							|
| **rem** 		| out reg 			| in valuetype 	| in valuetype 						| Remainder / modulo 																									|
| **jump** 		| out label 		| — 			| — 								| Unconditional jump 																									|
| **jump** 		| in valuetype 		| out label 	| — 								| Conditional jump 																										|
| **select** 	| in valuetype 		| out valuetype | const valuetype[] \| valuetype... | Selects from constant array or variadic arguments. Type is inherited from the first element; all args must match. 	|
| **load** 		| out reg 			| in var 		| — 								| Load variable into register; may be optimized to move or discarded 													|
| **store** 	| in reg 			| out var 		| — 								| Store register into variable; may be optimized to move or discarded 													|
| **move** 		| out reg 			| in valuetype 	| — 								| Move value; discarded if source and destination are the same register 												|
| **copy** | in source | in destination | in byteCount | Copies byteCount bytes from source to destination (VASM source-first order; C memcpy semantics). |
| **fill** | in address reg | in value_type | — | Fill the valid address from a typed payload. Its size is known at compile time; repeated-byte payloads can use C memset. |
| **new** | in reg | in value_type | — | Allocate sizeof(value_type) bytes using C malloc; store the numeric address in the register. |
| **free** | in address reg | in value_type | — | Release the allocation using C free; value_type supplies its compile-time object layout. |
| **cast** 		| in reg 			| out reg 		| — 								| Type-safe cast 																										|
| **rcast** 	| in reg 			| out reg 		| — 								| Reinterpret (bitwise) cast 																							|
| **min** 		| out reg 			| in valuetype 	| in valuetype 						| Minimum 																												|
| **max** 		| out reg 			| in valuetype 	| in valuetype 						| Maximum 																												|
| **nearest** 	| out reg 			| in valuetype 	| in valuetype 						| Nearest value 																										|
| **ceil** 		| out reg 			| in valuetype 	| — 								| Ceiling 																												|
| **floor** 	| out reg 			| in valuetype 	| — 								| Floor 																												|
| **trunc** 	| out reg 			| in valuetype 	| — 								| Truncate 																												|
| **abs** 		| out reg 			| in valuetype 	| — 								| Absolute value 																										|
| **neg** 		| out reg 			| in valuetype 	| — 								| Negation 																												|
| **sqrt** 		| out reg 			| in valuetype 	| — 								| Square root 																											|
| **copysign** 	| out reg 			| in valuetype 	| in valuetype 						| Copy sign from second operand 																						|
| **equal** 	| out reg 			| in valuetype 	| in valuetype 						| Equality comparison 																									|
| **nequal** 	| out reg 			| in valuetype 	| in valuetype 						| Inequality comparison 																								|
| **gthan** 	| out reg 			| in valuetype 	| in valuetype 						| Greater-than 																											|
| **lthan** 	| out reg 			| in valuetype 	| in valuetype 						| Less-than 																											|
| **gtequal** 	| out reg 			| in valuetype 	| in valuetype 						| Greater-than-or-equal 																								|
| **ltequal** 	| out reg 			| in valuetype 	| in valuetype 						| Less-than-or-equal 																									|
| **and** 		| out reg 			| in valuetype 	| in valuetype 						| Bitwise AND 																											|
| **or** 		| out reg 			| in valuetype 	| in valuetype 						| Bitwise OR 																											|
| **xor** 		| out reg 			| in valuetype 	| in valuetype 						| Bitwise XOR 																											|
| **lshift** 	| out reg 			| in valuetype 	| in valuetype 						| Logical left shift 																									|
| **rshift** 	| out reg 			| in valuetype 	| in valuetype 						| Logical right shift 																									|
| **yield** 	| — 				| — 			| — 								| Yields execution according to the current execution context. </br>**Synchronous:** emits a no-operation; execution continues immediately. </br>**Asynchronous:** uses the host-provided yield implementation, if available; otherwise behaves as a synchronous no-operation.</br> Takes no operands and produces no value.</br> Does not guarantee a particular delay or number of CPU cycles. 									|
| **ret** 		| — 				| — 			| — 								| Return from node/function 																							|
| **call** 		| in node \| event 	| args... 		| — 								| Call node or event; all args must be specified; use `_` to discard outputs 											|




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

Graphs must implement `Make`, `Copy` and `Destroy`. Graphs may contain asm nodes,
macros, normal nodes, events and variables. Object copying uses an explicit
`<Name>.Copy(graph)` operation; its implementation determines the copy behavior.
Copying a handle is not that operation.

#### Owning graph handles

Ordinary graph handles participate in reference counting by default:

```text
GraphName owned;
```

- Creating another owning handle to a live graph retains the same instance.
- Copying an owning handle increments the owning reference count; it does not
  clone the graph's fields or call the graph's `Copy` node.
- Releasing an owning handle releases its contribution to that count.
- Replacing an owning handle must retain the new referent and release the old
  one with a valid lifetime throughout the operation, including self-assignment.
- `const` does not suppress retention or release. A readonly owning handle is
  still an owner and still keeps its referent alive.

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
validity. Type descriptors must outlive the values that use them. Registry access
remains serialized by the host. This ownership contract does not add memory
instructions or enable runtime type-dispatch execution in VoidAssembly yet.

`WildcardSpecializer::Generate` and LLMLink `node.specialize` expose generated
source and a specialization key. Runtime arguments return a runtime-dispatch
requirement rather than an invented typed function. Automatic runtime dispatch
and memory forms such as `new r0, any.Type[r1]` still await the revised
VoidAssembly instruction contract. Substituting that source type is supported;
validating or executing the new allocation form is not enabled by this change.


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

## Nodes

Nodes format is defined as:

```
<optional:[Attribute]> <node|event|macro|asm> <name>(<optional:[Attribute]> <in|out> <optional:const> <type><optional:array-shape><optional:&> <paramname><optional: = defaultvalue>, ...) <optional: const> <optional: pure>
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
[attributes] in|out [const] Type[array-shape][&] name [= default]
```

The order is direction, optional `const`, type, optional array shape, optional
`&`, parameter name, and optional default. Defaults may be declared for inputs
or outputs; they do not change flow, mutability or passing mode.

Arrays retain their existing const/reference requirements. The scalar table below
does not redefine array layout or ownership. Graph-handle ownership and native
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

Nodes are invoked explicitly by name using the following form:

```
node <result> = <Type>.<Name>(input arguments)
```

### Call Semantics

- The call creates a node invocation in the execution graph
- All input arguments must be explicitly specified
- Outputs must be explicitly captured or discarded
- There is no implicit evaluation or execution order

If an output value is not needed, it must be explicitly discarded using `_`.

### Discarding Outputs

When a node has multiple outputs, unused outputs must be explicitly discarded.

```
discard Math.Add(a, b);
```

or for multiple outputs:

```
node n = SomeNode(a, b);
discard n.val 
```

### Calling Nodes on Graph Instances

When calling a node that belongs to a graph instance, the target is automatically set to self.

```
node ovalue = myGraph.Compute(x, y);
```
can be overwriten by doing
```
node ovalue = myGraph.Compute(target,x, y);
```

If the call is made outside of a graph context, the target graph is always required, even if the node is marked as `pure` or `const`.

### Calling Pure Nodes

Pure nodes:
- have no implicit `exec` flow
- do not mutate state
- may be freely reordered by the compiler

```
node sum = Math.Add(a, b);
```

### Calling Impure Nodes

Non-pure nodes implicitly include execution flow:

- `in exec execute`
- `out exec then`

These connections are created implicitly.

- Node calls are always explicit
- All inputs must be provided
- All outputs must be captured or discarded
- Graph instance targets must be specified when required

## Execution Flow (exec)

Execution flow in VoidScript is explicit and graph-based.  
There is no implicit control flow, sequencing, or branching.

The `exec` type represents execution flow only and does not carry data.

### exec Pins and Shapes

only macro or asm node types, may define exec pins with the following forms:

- `in exec execute`  
  Single execution input.

- `in exec[] do`  
  Multiple execution inputs (fan-in).

- `out exec then`  
  Single execution output.

- `out exec[] then`  
  Multiple execution outputs (fan-out).

These shapes are explicit in the node signature and preserved in the execution graph.

### Implicit exec Pins

For **non-pure nodes**, the following exec pins are implicitly present unless overridden:

- `in exec execute`
- `out exec then`

If the node defines:
- `out exec[] then` → the implicit single `then` is replaced
- `out exec finaly` → a final execution path is added

Pure nodes:
- do NOT have exec pins
- do NOT participate in execution flow
- are evaluated only through data dependencies

### exec Arrays

Exec arrays (`exec[]`) represent:
- multiple entry points (`in exec[]`)
- or multiple exit points (`out exec[]`)

They are indexed, ordered, and explicitly connected.

Example conceptual usage:
- a `Sequence` node exposes `out exec[] then`
- a `Combine` node may expose `in exec[] do`

There is no implicit behavior associated with exec arrays beyond explicit connections.

### Explicit exec Blocks

nodes and macros may define **named exec blocks** corresponding to exec pins.

```
execute:
{
    // primary entry
}

do 0:
{
    // first entry
}

do 1:
{
    // second entry
}

finaly:
{
    // final execution path
}
```

Each block maps directly to an exec pin.

### Calling Nodes with exec

Calling a non-pure node creates an execution edge from the current exec context to the node’s `execute` pin.

```
SomeNode(a, b);
```

This implicitly connects the current exec flow to `SomeNode.execute`.

If the node exposes `in exec[] do`, the caller must explicitly select which entry index to connect.

### Calling Macro Nodes with exec

Macros may define:
- multiple exec inputs
- multiple exec outputs
- exec arrays
- final execution paths

When a macro is called:
- its exec flow is inlined
- all exec pins are resolved at expansion time

Example:

```
MyMacro(exec);
```

This expands the macro body and connects the current exec flow to the macro’s entry exec pin.

### Multiple exec Inputs (Merging)

Nodes and macros may have **multiple exec inputs**, including exec arrays.

Example:
- inputA → A → B
- inputB → B

Both exec flows explicitly connect to `B.execute` (or `B.do[i]`).

There is no implicit merge operation.  
Merging occurs naturally when multiple exec edges target the same exec pin.

### Explicit Goto

Execution flow may be redirected explicitly using `goto`.

```c
goto TargetNode.execute;
```

Rules:
- `goto` creates an explicit exec edge
- there is no fallthrough
- execution continues only at the target exec pin

`goto` may target:
- `<name>`
- `<naem>[TargetID]`

### Branching, Branching Completion and Termination

A somfing like a `branch` node may splits execution into multiple exec outputs, taking 1 input (for example  `in exec execute, in bool cnd , out exec true , out exec false`).

There is no implicit merge after a branch.

After a branch splits execution into multiple exec paths, each path proceeds independently. The compiler does **not** insert an automatic merge node.

Instead, the compiler tracks active exec paths:

- If an exec path reaches an explicit continuation (for example a `goto`, a node call, or another exec input), execution continues normally.
- If an exec path reaches the end of its scope with no outgoing exec connection, that path is considered **completed**.

When **all exec paths spawned from a branch are completed**, the compiler considers the sequencing finished.

- If there is an enclosing execution context, the compiler inserts an implicit `goto` to the nearest valid entry point.
- If no valid entry point exists, execution terminates and the program exits.
- No implicit merge semantics
- No dangling exec paths

Execution always ends explicitly or by exhaustion of all exec paths.

### Sequencing
Sequencing is explicit and typically expressed using nodes that expose `out exec[] then`.
Each index in `then[]` represents a distinct ordered execution output.

## Historical prototype example (non-normative)

This older example retains superseded library-based scalar APIs, assignment
signatures and prototype syntax. It is not authoritative for current parameter
or ISA rules. Use the parameter sections above and the
[current core script](Content/Standard/Standard.VoidScript) for those definitions.

```cs
library bool
{
    asm Make(out bool value) pure
    {
        move r0, 0;
        store r0, value;
    }

    asm Make(in const bool const_value, out bool value) pure
    {
        move r0, const_value;
        store r0, value;
    }

    asm Assign(in bool var, in bool value)
    {
        load r0, var;
        store r0, value;
    }

    asm And(in bool A, in bool B, out bool value) pure
    {
        load r0, A;
        load r1, B;
        and r3, r0, r1;
        store r3, value;
    }

    asm Or(in bool A, in bool B, out bool value) pure
    {
        load r0, A;
        load r1, B;
        or r3, r0, r1;
        store r3, value;
    }

    asm Not(in bool A, out bool value) pure
    {
        load r0, A;
        not r1, r0;
        store r1, value;
    }
}

library int
{
    asm Make(out int value) pure
    {
        move r0, 0;
        store r0, value;
    }

    asm Make(in const int const_value, out int value) pure
    {
        move r0, const_value;
        store r0, value;
    }

    asm Assign(in int var, in int value)
    {
        load r0, var;
        store r0, value;
    }

    asm Add(in int A, in int B, out int value) pure
    {
        load r0, A;
        load r1, B;
        add r3, r0, r1;
        store r3, value;
    }

    asm Subtract(in int A, in int B, out int value) pure
    {
        load r0, A;
        load r1, B;
        sub r3, r0, r1;
        store r3, value;
    }

    asm Multiply(in int A, in int B, out int value) pure
    {
        load r0, A;
        load r1, B;
        mul r3, r0, r1;
        store r3, value;
    }

    asm Equal(in int A, in int B, out bool value) pure
    {
        load r0, A;
        load r1, B;
        equal r3, r0, r1;
        store r3, value;
    }

    asm LessThenEqual(in int A, in int B, out bool value) pure
    {
        load r0, A;
        load r1, B;
        ltequal r3, r0, r1;
        store r3, value;
    }
}

library FlowControl : global
{
	//core node executes code in sequence
	asm Sequence(in exec execute,out exec[Count] then)
	{
	execute:
		#for then.Count,i
		#coppy jump then[i];
		#end
        ret;
	}

	//core node if
	asm Branch(in exec execute,in bool Condition,out exec true,out exec false)
	{
	execute:
		load r0, Condition;
		jump r0, true;
		jump false;
	true:
		jump Branch.true;		    //link to exec var
        ret;
	false:
        jump Branch.false;		    //link to exec var
        ret;
	}

    macro ForLoopWithBreak(in exec execute,in int FirstIndex,in int LastIndex,in exec Break,out exec LoopBody,out int Index,out exec Completed)
    {
    	node index  = int.Make();
    	node broken = bool.Make(false);
    	node control = Branch(execute,bool.And(bool.Not(broken),int.LessThenEqual(index, LastIndex)))
    	{
    		true:
    		{
    			Sequence(control.true)
    			{
    				then 0:
    				{
    					goto LoopBody;
    				}
    				then 1:
    				{
    					index = int.Add(index, 1);
    					Index = index;
    					goto control.execute;
    				}
    			}
    		}
    		false:
    		{
    			goto Completed;
    		}
    	}
    	
    	execute:
    	{
    		index = FirstIndex;
    		Index = index;
    		goto control.execute;
    	}
    	Break:
    	{
    		broken = true;
    		goto control.execute;
    	}
    }

    macro While(in exec execute,in bool Condition,out exec LoopBody,out exec Completed)
    {
        node control = Branch(execute, Condition)
        {
            true:
            {
                Sequence(control.true)
                {
                    then 0:
                    {
                        goto LoopBody;
                    }
                    then 1:
                    {
                        goto control.execute;
                    }
                }
            }
            false:
            {
                goto Completed;
            }
        }
    
        execute:
        {
            goto control.execute;
        }
    }

    macro ForLoop(in exec execute,in int FirstIndex = 0,in int LastIndex = 1,out exec LoopBody,out int Index,out exec Completed)
    {
        node index = int.Make();
        node control = Branch(execute,int.LessThenEqual(index, LastIndex))
        {
            true:
            {
                Sequence(control.true)
                {
                    then 0:
                    {
                        goto LoopBody;
                    }
                    then 1:
                    {
                        index = int.Add(index, 1);
                        Index = index;
                        goto control.execute;
                    }
                }
            }
            false:
            {
                goto Completed;
            }
        }
    
        execute:
        {
            index = FirstIndex;
            Index = index;
            goto control.execute;
        }
    }

    macro FlipFlop(in exec execute,out exec A,out exec B,out bool IsA)
    {
        node state = bool.Make();
        node control = Branch(execute, state)
        {
            true:
            {
                goto A;
            }
            false:
            {
                goto B;
            }
        }
    
        execute:
        {
            state = bool.Not(state);
            IsA = state;
            goto control.execute;
        }
    }
```

## Native Void Assembly execution

The standalone C++ interpreter supports per-instance registers, native/assembly calls, typed storage and resumable async execution. LLMLink exposes assembly.execute and assembly.resume. See [interpreter API and validation](Tests/Interpreter.md).

Fixed VASM operand contracts and the parse/resolve/validate pipeline are documented in [instruction validation](Tests/InstructionValidation.md). Earlier branch-based HL-Tetris output is nonconforming and its lowering is blocked until rewritten against the fixed ISA.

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

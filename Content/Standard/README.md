# Core standard script

`Standard.VoidScript` is the canonical standard library source. It ships with the
plugin and is loaded automatically by the interpreter host and native node tools.
It is not pasted into each application script. C++ supplies scalar type metadata
and executes the fixed ISA; it does not generate or hardcode these node bodies.

Compilation views mark imported core declarations and their pins as read-only
(`IsReadOnlySource`). This is editor policy, not filesystem locking. Source,
assembly inspection and debug stepping remain available. The editor can present
the core script in a locked source tab. An explicit core-maintenance workflow can
edit the file; standard library file edits trigger the host's live-update path.

Literal-backed structs use the supported type names, e.g. `int.Add`, `float.Cast`, `bool.Not`,
`char.Make` and `char16.Assign`. Constructors initialize output; assignment takes
a mutable target reference. Arithmetic and conversion nodes are pure, assignments
have normal execution flow. Scalar conversions are explicit overloads.
`Wildcard`, graphs and interfaces have no invented scalar constructors.

`FlowControl` supplies global `Branch`, `Sequence`, `Trap` and `DebugBreak`.
Branch transfers to one output. Sequence uses the existing compile-time Count
specialization and links each output in order. Uninstantiated templates remain
source declarations rather than executable instruction bodies. High-level callback scopes and loop macros are bound before optimization.

Only used default nodes are lowered into application bodies. Explicit top-level
declarations override a same-named default library, and explicit global node names
override default global imports. Original application source/layout stays intact.

The Flax host exposes Standard Library Path. Standalone LLMLink locates the core
file relative to its development source; `VOID_SCRIPT_STANDARD_LIBRARY` overrides
that location for a distributed host. `standard.source` returns its source, and
`node.resolve`/assembly inspection expose readOnly metadata for core declarations.

## Loops

`While(in exec execute, in const bool& Condition, out exec LoopBody, out exec Completed)`
checks the caller's condition storage before each iteration, links LoopBody, and
rechecks the condition when that body returns. The condition must be addressable;
passing a snapshot of a computed condition will not reevaluate its expression.
There is no hidden iteration budget. A body that never changes a true condition
will keep running, as with a native synchronous while loop.

`ForLoop` and `ForLoopWithBreak` are high-level macro definitions with inclusive
FirstIndex/LastIndex bounds, Index output before the body, and a final-index guard
before incrementing. FirstIndex above LastIndex dispatches Completed immediately.
The breakable macro resets its per-instance break flag on execute; Break sets the
flag and the body continuation dispatches Completed without another iteration.

These high-level definitions are available for lookup/graph inspection. General
macro/callback binding is not implemented yet, so direct lowering deliberately
reports that limitation instead of pretending these macros already execute.
The ASM While node is executable and covered in raw and optimized interpreter tests.

## Struct extension and literal aliases

Scalar APIs are declared as `struct bool : const bool`, `struct int : const int`,
and so on. The const base is a compiler literal type, not a C++ base object.
It supplies the existing storage representation. Lowering records one implicit
`self` field for inspection; it adds no second value, allocation or source field.
Literal-backed structs may define API methods but cannot add instance data.
Readonly literal operands and mutable values remain distinct through flow/access metadata.

Normal struct extension uses `struct A : B`. Lowering combines A's own fields with
B's fields, recursively, retaining their declaring owners and source anchors.
The source type name remains A; generated storage has no unresolved inheritance.
Cycles, missing/non-struct bases and duplicate flattened field names are errors.
This describes fields; native offsets/alignment are still supplied by the target backend.
There is no new `extension` modifier or extension-method mechanism.

## Graph validity

The core script provides Graph.IsValid(in const graph& Graph, out bool IsValid)
using readonly Graph.RefCount metadata. The VM requires an explicit lifetime
provider; GraphLifetime::Query supplies one for tracked generation handles.
Empty, dead and stale identities report zero without reading released payloads.
The check does not retain or release the handle. Hosts must serialize access.
Automatic graph ownership lowering and the source IsDestroyed binding are pending.
See [the lifetime contract](../../README.md#standard-graph-validity-queries).

Generic graph/interface/struct/enum signatures constrain matching alongside
Wildcard while retaining concrete type identity. Aggregate specialization and
runtime reflection construction are separate work.

## Array

`Array<Element>` is defined in `Standard.VoidScript`, with an array-literal storage
base and source `Make`, `Copy`, `Destroy`, and `GetCount` methods.

```voidscript
Array<float> values = float[16,32];
// Same selection and construction:
[UseTemplate(typeof(Array))] float[16,32] other;
```

Storage is flat (512 elements). Use `values[index]`, `values.Count`, or
`values.Data`; no jagged allocation or automatic graph-element construction occurs.
`Copy` copies the base's typed buffer; graph elements retain shared references.
Array graphs themselves retain ordinary shared graph ownership. A custom graph
with the same literal-base contract may define a two-axis Make capture instead
of the standard flattened `count` capture. Resize/Add/Remove are not supplied yet.

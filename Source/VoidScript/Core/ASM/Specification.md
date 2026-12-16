### Instructions and Format
reg* = r0..99 <br>
valuetype* = `const int | const bool | const float | const enum | MemoryAddress | reg`<br>
typed range* = `Type[count] | Type[first..last]`

| Op | Arg1 | Arg2 | Arg3 | Arg4 | Description |
|---|---|---|---|---|---|
| **add** 		| out reg 			| in valuetype 	| in valuetype 						| - | Arithmetic addition																									|
| **sub** 		| out reg 			| in valuetype 	| in valuetype 						| - | Arithmetic subtraction 																								|
| **div** 		| out reg 			| in valuetype 	| in valuetype 						| - | Arithmetic division 																									|
| **mul** 		| out reg 			| in valuetype 	| in valuetype 						| - | Arithmetic multiplication 																							|
| **rem** 		| out reg 			| in valuetype 	| in valuetype 						| - | Remainder / modulo 																									|
| **jump** 		| out label 		| — 			| — 								| - | Unconditional jump 																									|
| **jump** 		| in valuetype 		| out label 	| — 								| - | Conditional jump 																										|
| **select** 	| in valuetype 		| out valuetype | const valuetype[] \| valuetype... | - | Selects from constant array or variadic arguments. Type is inherited from the first element; all args must match. 	|
| **load**      | out reg           | in var | - | - | Scalar storage loads its value. Aggregate storage loads its address; `.Data` explicitly takes any storage address. |
| **store**     | in reg            | out var | - | - | Store a register value into scalar storage. Aggregate pointer replacement is invalid; use copy/fill. |
| **move** 		| out reg 			| in valuetype 	| — 								| - | Move value; discarded if source and destination are the same register 												|
| **copy**      | in address reg    | in typed range | in address reg | in typed range | memcpy from the source span into the destination span; the source byte size must fit destination capacity. |
| **fill**      | in address reg    | in typed range | in integer value | - | memset the selected span using the low byte of the value. |
| **new**       | out address reg   | in Type[count] | - | - | Allocate count elements in the tracked program heap. A subrange is invalid here. |
| **free**      | in address reg    | - | - | - | Release an exact allocation base. Size comes from heap metadata, not an operand. |
| **cast**      | in TypeA[address reg] | in TypeB[address reg] | - | - | Read one A, convert its value to B, and write one B. No register value conversion is implied. |
| **rcast**     | in TypeA[address reg] | in TypeB[address reg] | - | - | Bit-copy one A into B; source and destination byte sizes must match. |
| **min** 		| out reg 			| in valuetype 	| in valuetype 						| - | Minimum 																												|
| **max** 		| out reg 			| in valuetype 	| in valuetype 						| - | Maximum 																												|
| **nearest** 	| out reg 			| in valuetype 	| in valuetype 						| - | Nearest value 																										|
| **ceil** 		| out reg 			| in valuetype 	| — 								| - | Ceiling 																												|
| **floor** 	| out reg 			| in valuetype 	| — 								| - | Floor 																												|
| **trunc** 	| out reg 			| in valuetype 	| — 								| - | Truncate 																												|
| **abs** 		| out reg 			| in valuetype 	| — 								| - | Absolute value 																										|
| **neg** 		| out reg 			| in valuetype 	| — 								| - | Negation 																												|
| **sqrt** 		| out reg 			| in valuetype 	| — 								| - | Square root 																											|
| **copysign** 	| out reg 			| in valuetype 	| in valuetype 						| - | Copy sign from second operand 																						|
| **equal** 	| out reg 			| in valuetype 	| in valuetype 						| - | Equality comparison 																									|
| **nequal** 	| out reg 			| in valuetype 	| in valuetype 						| - | Inequality comparison 																								|
| **gthan** 	| out reg 			| in valuetype 	| in valuetype 						| - | Greater-than 																											|
| **lthan** 	| out reg 			| in valuetype 	| in valuetype 						| - | Less-than 																											|
| **gtequal** 	| out reg 			| in valuetype 	| in valuetype 						| - | Greater-than-or-equal 																								|
| **ltequal** 	| out reg 			| in valuetype 	| in valuetype 						| - | Less-than-or-equal 																									|
| **and** 		| out reg 			| in valuetype 	| in valuetype 						| - | Bitwise AND 																											|
| **or** 		| out reg 			| in valuetype 	| in valuetype 						| - | Bitwise OR 																											|
| **xor** 		| out reg 			| in valuetype 	| in valuetype 						| - | Bitwise XOR 																											|
| **lshift** 	| out reg 			| in valuetype 	| in valuetype 						| - | Logical left shift 																									|
| **rshift** 	| out reg 			| in valuetype 	| in valuetype 						| - | Logical right shift 																									|
| **yield** 	| — 				| — 			| — 								| - | Yields execution according to the current execution context. </br>**Synchronous:** emits a no-operation; execution continues immediately. </br>**Asynchronous:** uses the host-provided yield implementation, if available; otherwise behaves as a synchronous no-operation.</br> Takes no operands and produces no value.</br> Does not guarantee a particular delay or number of CPU cycles. 									|
| **ret** 		| — 				| — 			| — 								| - | Return from node/function 																							|
| **call** 		| in node \| event 	| args... 		| — 								| - | Call node or event; all args must be specified; use `_` to discard outputs 											|
| **trap** | — | — | — | - | Panic: terminate the current execution with a trap diagnostic. Does not return to exec or node callers. |
| **debugbreak** | — | — | — | - | Request a host debugger break. A debugger hook may inspect or suspend execution; resume continues at the following instruction. Without a debugger hook, continue as a no-op. |
| **link** | label | — | — | - | Inline the target exec body. Returns inside the inserted body continue after this link; registers are shared with the parent. |

### Execution transfers

`jump label;` transfers execution without a return continuation. Conditional jump falls through only when its condition is false. Backward jumps are loop edges. `link label;` inserts the target body with a continuation at the instruction after the link. Expansion gives internal labels private names and rewrites its `ret` exits to that continuation. Recursive link expansion is invalid. `call` retains separate node/event invocation semantics and register ownership.

Pure node placements use link expansion. Implicit non-pure placements jump to their body and resolve the implicit then connection to the next statement. Explicit exec signatures retain their declared connections; no implicit fork or return edge is invented.

## Typed memory ranges

`Type[count]` selects `[0,count)` elements. `Type[first..last]` selects the
half-open element range `[first,last)`. Each bound can be a nonnegative integer
or an integer register. For base address A:

```
start = A + sizeof(Type) * first
bytes = sizeof(Type) * (last - first)
```

The type supplies layout, not an element value. `fill r0,int[10..200],1` fills
760 bytes on a target with 4-byte ints using byte 0x01 (not integer value 1).
`copy r0,int[10..20],r1,byte[80]` copies 40 source bytes into an 80-byte target
span. It performs no element conversion. Overlap follows memcpy semantics.

For casts, brackets contain the address of one value, not an element count:
`cast int[r0],float[r1]`. Numeric casts convert values; `rcast` preserves bits.
Nonprimitive conversion overload dispatch is not inferred. Raw struct ranges
use the source/compiler-reflected concrete layout; graphs, interfaces and
Wildcard ownership are not implicitly constructed or destroyed by memory ops.

`new`/`free` use a shared tracked heap. Freeing an interior, unknown or already
freed pointer is invalid. The heap retains sizes/alignment, checks spans of
tracked buffers and releases remaining buffers with its final owner. Host/native
storage can also supply addresses; capacity of unregistered foreign storage
remains the caller's contract. Null is accepted by free. Registers/variables are
not automatically cleared by free.

Both backends use the same typed-span rules and raw C allocation/copy/fill
operations. InterpreterHost.Memory supplies a program-shared heap; generated C++
can join that heap through vs_bind_memory_heap. The generated handle retains
shared ownership of allocator metadata so nodes can allocate and free across
backend boundaries. Hosts serialize shared allocator access.

### Declared type-member calls and typed addresses

Every `call` target must resolve to an existing node, ASM node or event declaration.
There is no synthetic `Type.Value` namespace and no name-based helper interception.
Compiler-generated struct lifecycle nodes are actual type members in the compilation
symbol table; user declarations and overloads use the same signature validation.

A raw graph-member call supplies `this` first. For Copy, the destination is this:
`call Element.Copy, Element[r8], Element[r7];` copies from source r7 into destination
r8. High-level `destination.Copy(source)` fills the receiver automatically. Generated
struct Copy uses the same destination/source order with an explicit first this pin.
`Element.SizeOf(out ulong)` is a per-type layout node and needs no instance.

In a call argument, `Type[rN]` refers to one typed value stored at address rN. It is
not a count or a raw integer-to-object conversion. The register must contain a
MemoryAddress; type, alignment and tracked allocation bounds are checked. Ordinary
reference and const rules still apply. Passing the same graph storage twice preserves
reference aliasing. Shared graph handles are borrowed for the invocation and changes
to mutable handle references are committed back to their original storage.

`add address, baseAddress, byteOffset` and `sub address, baseAddress, byteOffset`
perform byte-address arithmetic with an integer offset. Element offsets are computed
with the declared type SizeOf and ordinary multiplication. `copy` remains memcpy;
it does not call lifecycle nodes or increment shared ownership counters. Array
relocation transfers ownership and abandons the old storage without destroying the
relocated wrappers. No source-level Move lifecycle node is added.

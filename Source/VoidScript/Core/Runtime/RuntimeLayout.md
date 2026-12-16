# Shared runtime layout (ABI 2)

Generated C++, lowered VoidAssembly and the interpreter use the same object storage contract. Layouts are calculated for the compilation target; the numbers below describe the tested Windows x64 target.

| Representation | Size | Alignment |
|---|---:|---:|
| `VE_TypeInfo` | 152 | 8 |
| `VE_RuntimeObject<VE_Graph<Data>>` | 160 | 8 |
| Shared graph header | 32 | 8 |
| `WildcardValue` | 256 | 8 |

A graph value contains type information followed by a pointer to a stable, nullable shared slot. The slot points to a block containing a 64-bit reference count, an event table and an aligned graph payload. Native and interpreted owners use that same slot and count. The sidecar records the creator's cleanup callback; it is not part of the source graph's fields. Final release runs destruction once and clears the slot.

Struct fields occupy aligned inline storage. Graph fields inside a struct occupy the full graph wrapper, rather than a VM-specific integer identity. Wildcards use the same concrete runtime class in both backends: ordinary values own their storage, while graph values retain the graph's shared slot. Null graph fields still carry their resolved type information.

Handle retention is distinct from a language-level graph copy. A graph parameter passed by value invokes the user-defined destination `Copy(source)` node and destroys its temporary at return. Struct copies recurse through their fields. Reference parameters use the caller's storage.

## Reflection and the assembly view

`RuntimeTypeRegistry` creates stable type descriptors for a lowered module, including payload sizes, alignment, field offsets and event entries. Interpreter member access resolves those offsets into the actual payload. A native object can be viewed by the interpreter only after its descriptor matches the expected layout.

The structured VoidAssembly view includes `[RuntimeLayout(...)]` and `[RuntimeField(...)]` annotations, graph wrapper/shared-block declarations and the Wildcard representation. Graph receivers retain the graph type, for example `in Counter& this`; `this.field` resolves into its payload. These are layout descriptions, not new executable instructions. The complete display remains a C-like lowered listing rather than a high-level source round-trip format.

Native modules export `VE_GetNativeModule_v2`. Old modules must rebuild; the loader rejects the old ABI. Bytecode is not implemented by this change.

## Validation

`Tests/RuntimeLayout/Run.cmd` generates C++, compiles it into an AddressSanitizer test and checks exact sizes, alignment and field offsets against the interpreter. It checks shared field addresses and mutations in both directions, nested structs and graph fields, Wildcard retention, user Copy behavior and final destruction. The generated source also compiles with clang warnings treated as errors.

Array node tests exercise both VM modes and both generated C++ modes. The native inheritance regression preserves the existing reflected constructor/copy/destructor bridge. Flax host tests cover native compilation, caching, fallback and HL Tetris output parity.

## Lifetime boundaries

Type descriptors and executable cleanup callbacks belong to their module and must outlive borrowed objects. Managed native state is not transferred across DLL unload by this change; incompatible hot reload requires a reload. Native subclasses whose physical base layout differs from a script payload continue through the existing native bridge; they are not silently reinterpreted as matching layouts. Reference counting is not an atomic cross-thread ownership protocol.

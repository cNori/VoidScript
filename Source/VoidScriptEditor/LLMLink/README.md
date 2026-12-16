# LLMLink

Editor-side C++ interaction layer for VoidScript. It uses stdin/stdout and JSON
messages, with no MCP SDK, socket or standard-library containers.

## Wire format

One UTF-8 packet per line. Embedded newlines must be escaped inside JSON strings.
The prefix spellings below are intentional:

```text
VECommand:{"jsonrpc":"2.0","id":1,"method":"ping","params":{}}
VERresponce:{"jsonrpc":"2.0","id":1,"result":{"protocol":"LLMLink","version":1}}
```

Request IDs may be numbers, strings or null. Requests without an ID are
notifications and receive no reply. Arrays of requests are not supported.
`params` may be an object or array and defaults to `{}`. Invalid requests return
JSON-RPC error objects. Unprefixed lines are ignored. Request lines are limited
to 4 MiB; oversized lines are drained before reading the next packet. Each reply
is flushed immediately. Keep logs on stderr.

## Host integration

Implement `LLMLink::Host::Invoke` and pass it to `LLMLink::Run(host, input, output)`.
The method and params are borrowed only during the call. Return `false` for an
unknown method, or fill `resultJson` with one valid JSON value and return `true`.
`ping` and `shutdown` are handled by the transport. `shutdown` ends the link loop,
not the editor process. The host owns the streams and their lifetime.

The loop blocks: run it on a dedicated host thread and marshal editor changes
to the editor thread. Do not write to the response stream from other threads.
`Session::Process` is available for hosts that already manage their own I/O.
On Windows set stdin/stdout to binary mode when using the standard streams;
the standalone entry point demonstrates this.

The plugin can replace the standalone host process while clients keep the same
wire format. The supplied Python `Client(command)` accepts an executable and its
arguments and keeps that process alive for multiple requests. It is synchronous;
the caller must impose a timeout/watchdog for an unresponsive host.

## Build and test

Run `Build.cmd` with MSVC installed, then `python smoke_test.py`.
The executable is `bin/LLMLink.exe`; it runs `GeneratorHost` (plus `echo`).
`Main.cpp` is enabled only with `VOID_SCRIPT_LLMLINK_STANDALONE`, so it contributes
no `main` function to the Flax editor module. `Link.cpp` is in the editor module's
source tree for the normal Flax build.

## Generator commands

`source.generate`: `{ "source": "graph A {}" }` parses and generates the complete
source while retaining existing layout. On parse failure it returns `ok:false`,
diagnostics and the retained source text.

`node.build`: `{ "source": "node N(in int x) {}", "declaration": "N" }` invokes
`NodeDeclaration.Build()` and returns the complete node definition, not a call.
The core builder regenerates the signature from parameter metadata, keeps the
existing body and emits manually added locals and instances. Generated instance
placements remain attached to their instances. Repeated Build calls replace
those placements rather than duplicate them.

`node.generate` emits a call through `NodeInstance.TryGenerate()`:

```json
{
  "source": "library Math { node Add(in int a, in int b = 2, out int value) {} }",
  "declaration": "Math.Add",
  "name": "add0",
  "inputs": { "a": "1" },
  "attributes": "[Position(10, 20)]",
  "pinAttributes": { "a": "[Route(3, 4)]" }
}
```

This returns `[Position(10, 20)] node add0 = Math.Add([Route(3, 4)] 1, 2);`.
Each command returns `{ "ok": true, "source": "...", "error": "", "diagnostics": [] }`
on success. Commands are stateless and do not write files. A qualified declaration
name selects the node to build/call. Input expressions are strings; defaults fill
unspecified inputs. These expressions are source fragments, not type-checked
connections yet. Missing required inputs and stale instance pins fail generation.
Output expressions/attributes are rejected until output-connection generation
exists. Existing body statements remain source-backed; parsing them into call
instances and graph connection lowering are separate pending work.

Run `python generator_test.py` to test these commands through a persistent process.
The core uses a host-independent export macro so the editor module can link to
the language module as well as build the standalone executable.

Live editor manipulation and compiler execution still require further host
commands and editor-thread integration. No live editor process is connected here.

## In-memory construction session

One `GeneratorHost` owns one document session across requests. These commands do
not read/write project files. Each mutation returns `ok`; failures include `error`
and `diagnostics` and do not commit a partially configured instance.

| Method | Parameters | Result/action |
| --- | --- | --- |
| `graph.open` | `source` | Parse/replace the document; an empty string starts a new one. Failed parsing preserves the old session. |
| `graph.declare` | `source` | Append one top-level node/asm/macro/event definition. Reject duplicate names. |
| `graph.addNode` | `owner`, `declaration`, optional `name`, `inputs`, `attributes`, `pinAttributes` | Add a call instance to a node or macro body; return its `name`. Uses the same input/attribute format as `node.generate`. |
| `graph.inspect` | `owner` | List constructed instances and their pin names, directions, expressions and attribute counts. |
| `graph.members` | `owner` | List variables, properties and node definitions in source order, including their access scope. |
| `graph.setInput` | `owner`, `node`, `pin`, `expression` | Set an input's source expression. Output pins cannot be written through this command. |
| `graph.setAttributes` | `owner`, `node`, `attributes`, optional `pin` | Replace instance or pin attributes; `""` clears them. |
| `graph.removeNode` | `owner`, `node` | Remove the call instance from its owner. |
| `graph.generate` | none | Build edited definitions and return the complete document in `source`. |

`owner` and `declaration` are qualified declaration names. `node` is the instance
name returned by `graph.addNode`, unique inside its owner. Auto names are assigned
when `name` is omitted. Incomplete calls may be constructed; generation reports
missing required inputs until supplied. Inputs may reference another instance
using source text such as `sum.value`. This is not yet a typed graph-link model.

Graph properties use C# syntax (`int Health { get { ... } private set { ... } }`).
Each accessor is a node declaration with an implicit typed `value` pin: `out` for
the getter, `in` for the setter. `Player.Health.get` and `Player.Health.set` are
valid owner paths for accessor bodies. Automatic accessors (`get;`, `set;`) are
preserved as bodyless declarations and cannot receive call instances. Automatic
backing storage and accessor execution lowering are not implemented yet.

Interfaces contain only `event` signatures and property signatures, for example
`interface I { event Tick(in int value); float Health { get; set; } }`.
Interface getter/setter declarations have event/function-pointer type, not
automatic-property implementation state. Variables, regular nodes, asm/macros,
nested containers and implementation bodies are rejected with diagnostics.
`graph.members` identifies these signatures as `event`. Run `interface_test.py`
for the end-to-end interface checks.

Structs contain fields only. Libraries contain fields and function declarations
(`node`, `asm`, `macro`, `event`), exposed in `LibraryDeclaration.Functions`.
Properties and nested containers are rejected in structs/libraries. Enums contain
enum fields only and record `UnderlyingType`. That type must be a fixed-size core
numeric or character scalar, excluding arrays, `Wildcard` and user-defined types.
Omitting the enum base type uses `int`; enum values are not automatically numbered
or constant-evaluated by this parser. Run `container_test.py` for these rules and
construction of a library function body through the link.

Access scopes apply to variables, properties and node definitions. An explicit
member/accessor access modifier overrides its containing scope. Unspecified
access remains `default`; the parser does not impose a target-specific policy.
Run `python property_test.py` to check property/member inspection and construction
through the link.

`graph.inspect` lists instances created through these commands. Calls already in
opened source remain preserved text; source-to-instance parsing is still pending.
`graph.open` replaces the in-memory model, so constructed instance handles are
session-local. No debugger/execution commands are implemented yet.

Run `python construction_test.py` to construct, inspect, edit, generate and remove
a two-call node body through the persistent stdio connection, including failure
recovery. The stateless generator and transport checks remain in
`generator_test.py` and `smoke_test.py`.

## Global libraries and overload lookup

`library Flow : global` imports function names into unqualified lookup, so both
`Branch(...)` and `Flow.Branch(...)` can identify the function. Every registered
parsed source is searched by `FunctionLookup`; registering the same Source twice
does not duplicate candidates. Non-global libraries require qualification.
Private/protected functions are not imported as bare names. Qualified lookup in
this tooling can still inspect private declarations; full caller access and
lexical-scope checks belong to the pending body binder.

`node.resolve` accepts `source`, `declaration` and `arguments`, for example:

```json
{"source":"library Flow : global { event Branch(in exec execute, in int condition, out exec yes, out exec no); }","declaration":"Branch","arguments":["int"]}
```

The result includes `ok`, `status`, `qualifiedName` and candidate input signatures.
Statuses are `found`, `not_found`, `no_matching_overload` and `ambiguous`. Arguments
may be type strings (`"int"`, `"float"`, `"int[4]"`) or objects such as
`{"type":"int","lvalue":true,"readonly":false}`. A mutable reference requires a
writable lvalue; a const reference may accept a temporary. Exec inputs and output
pins do not count as data arguments. Defaults can satisfy missing inputs, exact
types beat Wildcard matches, and tied best matches are errors. No implicit numeric
conversions or generic array-dimension inference are performed; shapes must match.

The same optional `arguments` metadata selects overloads in `node.generate`,
`node.build` and `graph.addNode`. Without it, a unique name can be selected, but
multiple overloads are rejected rather than guessed. Expression strings in
`inputs` are not currently type-inferred. Run `lookup_test.py` or the native
`Tests/RunLookupTests.cmd` to verify lookup. Existing high-level bodies still need
the binder to call this resolver; adding lookup does not implement that binder.

## Assembly previews

node.assembly previews a declaration; graph.assembly previews a persistent bound
node graph and optional selected instance. Both return raw/optimized VASM, typed
slots and instruction source maps. See Tests/Lowering.md for API and current
binding limits. Run assembly_test.py after building this host.

`assembly.inlineAccessors` applies the native scalar accessor pass to compiled
ASM bodies with explicit receiver/storage bindings. It returns assembly, source
maps and an `inlined` count. See `Tests/Lowering.md` for arguments and fallback
rules; `accessor_test.py` checks this API. This does not provide the pending native
high-level binder. Property member metadata includes reference/const/array shape
so tooling does not accidentally treat a reference return as a scalar copy.

## Shared source model

The source.open, source.inspect, source.addDeclaration, source.addMember, source.readField and source.setField commands use the shared C++ source reader/builder. See [C++/C#/RPC source tools](../../VoidScript/Core/Text/SourceModel.md).

# Shared VoidScript source tools

`SourceBuilder.h`, `SourceReader.h` and `SourceModel.h` operate on the same parsed
source anchors used by the compiler. They are standalone C++ and do not depend on
Flax, JSON or libclang. New source is parsed before an operation commits; editing
an initializer replaces the affected declaration and preserves surrounding source.
These APIs construct source, not a second language or a runtime object instance.

```cpp
Source source;
source.Parshe(text);
VE_SourceReflect reflect(source);
VE_lib lib = reflect.GetLibrary("VoidProjectInfo");
VE_field field = lib.GetField("Type");
SourceModel::Text value, error;
field.ReadString(value, error);
field.SetInitializer(SourceModel::Text("u8\"FE_VES_HOST\""), error);
```

Readers expose libraries, graphs, structs, enums, interfaces, blueprints, nodes,
fields, properties, parameters, attributes, type formats and initializer trees.
The declaration pointer exposes the complete existing compiler metadata; array and
group values retain `Elements`, attributes and tokens. Dotted container paths such
as `Panel.Draw` resolve child nodes. Handles own source anchors; reacquire handles
after replacing or reparsing their containing declaration/document.

`SourceBuilder::Declaration` builds every container/callable kind, with templates,
extensions, attributes, fields, parameters, bodies and member anchors.
`SourceBuilder::Field` builds fields/parameters with const/reference/flow/access
metadata and an optional initializer. `SourceModel::Create` and `CreateMember`
accept complete declaration snippets for properties, accessors and arbitrary valid
syntax. `AddRoot` and `AddMember` insert those declarations into existing trees.
`SetInitializer` supports fields, parameters and enum entries. Compiler binding and
lowering still perform semantic checks; parsing is not a substitute for them.

```cpp
SourceBuilder::Declaration graph;
graph.Name = SourceModel::Text("Panel");
SourceBuilder::Field width;
width.Name = SourceModel::Text("Width");
width.Type = SourceModel::Text("int");
width.HasInitializer = true;
width.Initializer = SourceModel::Text("320");
graph.Fields.Add(width);
graph.AddTo(source, error);
reflect.GetGraph("Panel").AddMember(
    SourceModel::Text("node Draw(in float scale) {}"), error);
```

The native Flax `VoidScript.VESourceDocument` owns a source tree and exposes parser,
inspection, declaration/field creation and initializer edits through generated
C# bindings. `SourceReflection.cs` supplies scoped fluent handles:

```csharp
var document = new VoidScript.VESourceDocument();
document.Parse(text);
var reflect = new VoidScript.VE_SourceReflect(document);
var lib = reflect.GetLibrary("VoidProjectInfo");
var field = lib.GetField("Type");
string value = field.ReadString();
field.SetInitializer("u8\"FE_VES_HOST\"");
// document.Generate() returns the edited source; the host controls saving.
```

C# exposes typed string/bool/unsigned readers plus raw initializer source. Native
API methods and managed wrappers use the same source operations as C++.
`GetLastError()` describes failed operations. The C# facade requires the Flax host;
the C++ core remains standalone. Source documents are mutable editor objects;
synchronize concurrent access in the owning host.

LLMLink uses its opened document (`source.open` or existing `graph.open`):

| Method | Parameters |
| --- | --- |
| source.open | source |
| source.inspect | optional container |
| source.addDeclaration | declaration |
| source.addMember | container, declaration |
| source.readField | container, field |
| source.setField | container, field, initializer |

Declaration and initializer arguments are VoidScript source strings. JSON is the
RPC envelope. `graph.generate` returns the edited document; pending instance edits
must be generated before source-tree edits. The host owns file paths and saving.

Validation: `Tests/SourceModel/Run.cmd`, `Tests/SourceModel/RpcTest.ps1`, and the Flax
editor build for generated C# interop.
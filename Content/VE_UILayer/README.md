# VoidScript UI window

Open **Tools → VoidScript: Open UI Window** in Flax Editor. The program is
`Content/VE_UILayer/Window.VoidScript`. Edit its `Draw` and `Update` nodes,
then save the file to compile and update the live window. Close UI Window releases
 the program; Open UI Window can explicitly restart it.

The native constructor, callback binding and Show call are all VoidScript:

```voidscript
graph Window : FlaxEngine.Window
{
    node Make(in const FlaxEngine.CreateWindowSettings& settings)
    {
        base.Make(settings);
        BindDraw(Draw);
        BindUpdate(Update);
        Show();
    }
    node Draw() { /* reflected Render2D calls */ }
    node Update(in float deltaTime) { /* UI update */ }
    node Destroy() { base.Destroy(); }
}
```

Reflection discovers public native `Delegate<>` and `Delegate<float>` fields and
emits visible BindDraw/BindUpdate source declarations plus their C++ invocation
adapters. There is no handwritten window host, draw proxy or update proxy.
The small C# Tools launcher loads this file and pumps the generic interpreter
compilation update from EditorUpdate, so saved edits work outside play mode.

A named node used as the binding argument becomes an Event value. The compiler
checks its parameter signature against the reflected delegate; raw addresses and
incompatible targets are rejected. Instance targets capture a borrowed shared slot,
so callbacks stop when their graph dies without creating an ownership cycle.
Native delegates retain a revocable callback target; module teardown revokes it
before freeing interpreter methods. These callbacks execute on the host's calling
thread and require serialized access to the interpreter.

Current scope: no-argument and one-float void callbacks; library functions and
methods bound inside their own graph are supported. These callbacks currently use
the interpreter. PreferedCppCompile falls back with an explicit diagnostic for a
module containing callback targets. Native callback code generation, other delegate
signatures, explicit unbinding and persistent Event fields are follow-up work.
Compatible edits preserve the native window and fields, and retarget existing
Draw/Update leases to the replacement module and graph. Changed callback signatures
or incompatible fields reject the replacement and leave the last good code active.

Validation: `Tests/WindowProjection/RunLive.ps1` starts Flax with its real graphics
device and executes this source, checking signature rejection, native construction,
Show, Render2D Draw, float Update and destruction. `Tests/NativeCallbacks/Run.cmd`
uses AddressSanitizer to verify copied native callback leases and revocation.

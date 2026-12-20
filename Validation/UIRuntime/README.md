# Headless UI checks

Run `Validation\RunUI.cmd layout` or `Validation\RunUI.cmd input` from an x64 Visual Studio developer environment. The script locates the tools with vswhere if needed. It compiles sequentially, then runs one low-priority process. The check has a sixty-second hard deadline; it never launches Flax Editor.

These checks read the implementation's actual VoidScript method bodies and retain only the functions used by each unit, to keep cold compile/bind costs bounded. Geometry declarations mirror POD math fields; drawing functions are stubs. This does **not** validate the Flax ABI or GPU output.

- Layout: graph/storage construction, stable counts, depth-first ordering, measurement, arrangement, exact `(10,20,300,40)` rectangle through runtime reflection, then an unchanged-bounds layout call.
- Input: capture/down/up, checkbox state, focus/change/activation event order and UserId, and draining an empty queue.

`Validation/WidgetTree.VoidScript` also contains the larger combined fixture. Full retained-editor compilation and observed live brush rendering were checked separately. Mouse interaction still fails the quick-click test. See [the live test record](LiveResults.md) for reproduction and limits.

## Core widget suite

Run `Validation\RunWidgets.cmd` from the plugin root. It builds sequentially and runs the actual `UI.VoidScript` imports, then generates and executes C++ in both optimization modes. No editor is launched. The fixture covers progress, numeric editing, text editing, composite selection, key capture, animation draw commands, pooled lists, tree visibility, safe/dynamic layout, popup ordering/dismissal, grid spans, additional controls and child-content button activation.

The fixture's draw recorder checks commands and geometry, not rendered pixels or native input delivery. Public API and limitations are listed in [the widget inventory](../../wiki/UI-Widgets.md).

## Designer workspace

`Validation\RunDesigner.cmd` checks the actual `DesignerSurface` imports, invokes one constructed surface per interpreter mode, then runs the matching generated C++ cases. It also lowers `DesignerWindow` against the generated Flax catalogue without creating a native window. It runs sequentially and never launches Flax Editor.

Cases cover pane arrangement, panel-child additions, subtree deletion/undo, numeric inspector changes, preview parent mapping and zoom. This is separate from live mouse/GPU testing.

## UI document assets

`Validation\RunUIAsset.cmd` validates the shipped blank asset and nested document file round trips, then tests the designer's retained asset path and unsaved-change guard. Both fixtures run in raw/optimized interpreter and generated C++. Tests write their round-trip files under Cache/UIRuntime. They do not launch Flax or click the content browser.

The proxy registration and generic ExecuteText bridge are compiled by the plugin build. The managed adapter registers `UIEditor.Document` as User Interface in the shared `.VoidAsset` proxy; double-click dispatches to `UIEditor.UIEditorProgram.OpenAsset`.

# Live UI editor verification

The retained designer was run in the interpreter in a real Flax 1.13 window. Only one FlaxEditor process was allowed at a time; each native rebuild was performed after closing/removing that recorded process. No scene or user asset was saved.

## Rendering: passed for the observed cases

- ColorBrush: solid chrome/canvas colours, button fills and the selected element's border were visible.
- TextBrush: toolbar, palette, hierarchy and layout labels were readable through the current bitmap-glyph renderer.
- ImageBrush: a real UI.WidgetTree image rendered a 2x2 opaque RGBA8 sample, scaled to 128x128. Red/green were the upper row and blue/white the lower row. The sample was placed outside the preview so it was not hidden by the preview background.

This does not verify texture assets, font shaping, all opacity/clipping combinations, or the native C++ rendering backend.

## Actual OS mouse input: not passed

Quick palette clicks were missed: the document remained at two elements and the press counter remained zero. The test did not inject pointer state or invoke UI commands instead of clicking. A held drag was observed by the interpreter (press count increased and selection changed from 1 to -1), but successful element movement and reliable palette/undo/redo activation were not demonstrated.

The designer now also queries the existing mouse-down/up APIs and drains event queues only while actions remain (bounded to 32 iterations). Those changes did not make the final quick-click check pass. The remaining polling/event-delivery problem must be fixed before claiming fully interactive mouse support.

## Shutdown observation

Closing/reloading the native window logged `GPUResource 'Swap Chain (backbuffers)' has not been disposed before destruction`. Native window resource shutdown is therefore not verified as clean. The test editor was closed and its recorded ghost process terminated; a final Win32_Process query found no FlaxEditor processes.

## Fixes exercised by this test

Canonical include paths; concrete Float2 reflection; inherited blueprint fields/methods; ordinary graph-method calls; cached immutable type/container lookups during execution; null graph RefCount reads; fixed inline arrays passed as readonly descriptors; full typed graph-return storage. The test-only four-colour image does not modify the product designer source.

Permanent regression cases are `UILiveCases` in `Validation/Language.VoidScript`: independent inherited blueprint instances (51), null graph validity (0), fixed pixel-array arguments (65535), and graph results from Array.Get (42). All four regressions pass in both interpreter modes and both generated C++ modes. The broader language suite also passes, as do the native enum identity/call checks and headless layout/pointer-capture checks. Renderer declarations in that standalone runner are explicit stubs; they do not prove GPU rendering.

## Repeating the live check

1. Run `Validation/UIRuntime/PrepareLive.ps1` from this repository. It creates `Cache/UILive/DesignerLive.VoidScript` from the current product designer with counters and an image sample. It does not launch an editor.
2. With no existing FlaxEditor process, launch this plugin's project with `VOID_SCRIPT_UI_LIVE` set to the absolute `Cache/UILive` path. The opt-in `UILiveSmoke` test host is inactive without that environment variable. It uses isolated project settings and the interpreter backend.
3. Write a new command string to `Cache/UILive/command.txt`: `open 1`, then `probe 2`, etc. A changed suffix lets the same command run again. Read `state.txt` for element count, selection, completed draw count and observed presses.
4. Use actual mouse clicks/drags in the designer. Do not equate a visible tool cursor/highlight with UI activation: verify the counters and changed document.
5. Send `exit 3`, verify the recorded editor has exited, and check for background FlaxEditor processes before another launch. Never start overlapping instances.
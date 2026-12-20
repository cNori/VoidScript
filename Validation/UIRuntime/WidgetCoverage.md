# Core widget validation

The headless suite passed all 13 cases in both raw and optimized interpreter execution and in both generated C++ modes:

- Progress clamping and fill geometry
- Numeric entry, commit, stepping and clamping
- Caret editing, readonly state and multiline metrics
- Combo selection and expandable content
- Key capture and cancellation
- Loading-indicator timing and draw-command counts
- 100,000 logical list items with a reusable 16-row pool
- Tree expansion and visible-item mapping
- Safe-zone padding and dynamic child removal
- Popup stacking, outside-click and Escape dismissal
- Grid cells and spans
- Editing aliases, tri-state checkboxes, modifier chords and vertical scrollbars
- Pointer activation through button child content

Markers: `WIDGET_VM_PASS`, two `WIDGET_NATIVE_PASS`, `WIDGET_CPP_CHECKS_DONE`.

The existing language validator and its native outputs passed (`LANGUAGE_VALIDATION_PASS`), followed by native-enum/layout/input checks (`FINAL_REGRESSIONS_PASS`). The Windows x64 Development plugin build succeeded with one build worker.

No Flax Editor was launched. Drawing uses a headless command recorder; this does not establish GPU rendering correctness or native mouse delivery. The earlier live quick-click problem is unchanged; see LiveResults.md. The gallery source is supplied as a host integration example, not a separately verified live window.

Reproduce the widget checks with `Validation/RunWidgets.cmd`. Logs from this run are under `Cache/UIRuntime` and `Cache/UILive` and are not source assets.
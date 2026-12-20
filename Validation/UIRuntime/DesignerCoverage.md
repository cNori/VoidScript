# Designer workspace validation

The four exported designer cases passed in raw and optimized interpreter execution and in both generated C++ modes:

- Layout: palette/hierarchy to the left, viewport in the center, inspector to the right.
- Hierarchy: adding children to a panel, deleting its subtree and restoring it through undo.
- Inspector: changing slot position and dimensions through the bound numeric controls.
- Preview: mapping stable document parent IDs to retained preview handles and applying zoom.

The fixture constructs one editor surface per mode and verifies clean destruction. Markers: `DESIGNER_VM_PASS`, two `DESIGNER_NATIVE_PASS`, `DESIGNER_CPP_CHECKS_DONE`.

The actual DesignerWindow lowered successfully against the generated Flax catalogue (`DESIGNER_HOST_LOWER_PASS`). The existing layout/input checks passed afterward (`FINAL_REGRESSIONS_PASS`).

No Flax Editor was launched; final process inspection found no designer test or editor process remaining. Draw calls use a headless recorder, so native mouse delivery and GPU rendering are not established by this run. Save/load remains the existing ScriptableAsset implementation; the new tests do not perform file round trips.

Run `Validation/RunDesigner.cmd` from the plugin root to reproduce the checks sequentially. Current logs are in `Cache/UIRuntime/designer-final.log`, `designer-cpp.log`, `designer-host.log` and `designer-regressions.log`.
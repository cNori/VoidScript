# UI asset validation

- The shipped empty UI template loads as UIEditor.Document with Count=0.
- A two-element nested document saves and loads with its parent relationship intact.
- The designer retains a copied path after the temporary input text handle is released.
- A dirty document refuses another open request, retaining the current document and save destination.
- Save/reload preserves edited slot offsets; the rejected destination remains an empty asset.

Both fixtures pass in raw/optimized interpreter and generated C++ modes. The actual designer lowers against generated Flax declarations, and the native/managed plugin build passes. No live content-browser interaction was performed. The post-shutdown Flax ghost blocking installation was identified from its closed log and removed; final process inspection is recorded separately in the tool results.

Reproduce with Validation/RunUIAsset.cmd. Logs: Cache/UIRuntime/ui-asset-final.log, ui-asset-cpp-final.log, ui-asset-surface.log, ui-asset-surface-cpp.log, ui-asset-host.log and ui-asset-build-final.log.
## Creation menu regression

A real Flax editor run now verifies that its `CreateNewContentItemMenu` builder discovers the public proxy and produces an enabled New / VoidScript Asset / User Interface entry without the custom item-context hook. Default creation with no registration argument produces a UIEditor.Document asset. The existing native proxy checks also pass. Marker: CONTENT_PROXY_PASS. The one test instance exited and its post-shutdown process was removed.

## Dedicated UI blueprint opening

`.VEUIBlueprint` uses the existing snapshot bytes and has its own New / UI Blueprint proxy. The launcher explicitly supplies the standard library, fixing the missing Asset tag declaration during actual runtime compilation. An end-to-end engine test created a file, resolved its content item/proxy, opened it, and confirmed a running interpreter. The native designer window was visually verified with palette, hierarchy, grid viewport, inspector and the UI ASSET LOADED status.

Opt-in runner: VOID_SCRIPT_UI_ASSET_TEST points to a result folder; result.txt becomes UI_ASSET_OPEN, then writing close to command.txt closes the owned test session and reports UI_ASSET_OPEN_PASS. The test removes its own temporary asset.

The live open test completed with UI_ASSET_OPEN_PASS. The designer was visibly rendered from the created .VEUIBlueprint file. Closing still logged the previously observed native swap-chain disposal error; this does not prevent asset opening and remains a window-lifetime cleanup issue. The completed test process and its shutdown ghost were removed.

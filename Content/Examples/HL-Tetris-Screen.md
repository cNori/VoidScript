# Playable HL Tetris in Flax

Open `HL-Tetris.scene` from the plugin's Content/Examples folder, press Play,
and click the Game view for keyboard focus. The scene uses the native C++
`VoidScriptScreenScript`, which derives from the generic `VEInterpreter`.

Controls:

- Left/right arrows: move, with a 0.18-second initial repeat delay and 0.07-second repeat.
- Up arrow: rotate. Down arrow: repeated soft drop.
- Space: hard drop. P: pause/unpause. R: restart.

The frontend draws the board, ghost piece, next piece, score, lines, level,
instructions and pause/game-over overlays. Layout follows the render viewport;
glyphs use a small native bitmap font and require no font asset.

The component's configuration is:

```
SourcePath = Plugins/VoidScript/Content/Examples/HL-Tetris-Screen.VoidScript
ApplicationLibraryPath = Plugins/VoidScript/Content/Examples/HL-Tetris.VoidScript
StandardLibraryPath = Plugins/VoidScript/Content/Standard/Standard.VoidScript
GraphName = (empty; the marked Entry library selects itself)
```

The frontend replaces the companion library's Entry container and reuses its
gameplay definitions. Application imports retain data, bodies and exports;
standard defaults remain demand-driven. Both saved files participate in live
reload. No include directive or game-specific branch was added to the language,
interpreter, storage resolver or call linker.

`Source/VoidScript/Host/ScreenHost.h` defines the generic scalar C++ boundary:
viewport dimensions, key state/presses, filled/outlined rectangles, glyphs and
numbers. Its implementation calls real Flax Input and Render2D. These are our
native UI helpers, not claims that Flax itself provides a DrawNumber function.
The existing reflection pipeline generates all eight declarations and typed
bridges. They are linked by the same EngineBindings catalogue as other native
calls; no manually registered TetrisHost/TetrisBuffer bindings are used.

The native screen component supplies Render2D Begin/End around the ordinary
Entry.Draw callback. The generic VEInterpreter can run the same program and
keyboard Tick; drawing needs a render context, which the screen component adds.
The standalone core also runs it with a host-provided implementation of Screen.

`Tests/ScreenTetris/Run.cmd` reflects the actual C++ screen header, then tests
the actual frontend and gameplay with scripted keyboard state and recorded draw
calls in raw/optimized VM and both generated C++ modes. These fixtures provide
input/output endpoints; they do not emulate gameplay. The scene was also checked
in the real Flax Game view. The isolated scene does not replace the project's
default scene or overwrite the user's existing scene.

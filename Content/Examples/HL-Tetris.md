# High-level Tetris

For the playable Flax frontend, open [HL-Tetris.scene](HL-Tetris.scene) and see
[screen setup and controls](HL-Tetris-Screen.md). This file remains the reusable
headless gameplay library.

Load `HL-Tetris.VoidScript` with `../Standard/Standard.VoidScript`.
It is a self-contained headless gameplay example: seven-bag randomizer,
four-by-four pivot rotation with simple kicks (not SRS), collision, soft/hard
drop, row compaction, scoring, pause/restart and a ghost-piece snapshot.
No TetrisHost/TetrisBuffer external bindings are required; both libraries are
implemented here using standard source functions and typed memory operations.

`[ProgramEnttry, Export] library Entry : global` provides:

- `main(out int errorcode)`: allocate board/bag, reset and return status 0.
- `Tick(in float deltaTime)`: update gameplay, then clear the input pulse mask.
- `Draw()`: produce the current 10x20 snapshot without advancing gameplay.
- `Destroy()`: release board/bag and clear their addresses.

`TetrisHost.SetButtons(mask)` supplies one-tick control pulses. Bits 0 through 6
are left, right, rotate, soft drop, hard drop, pause and restart. A frontend can
implement held-key repeat by sending repeated pulses. `SetSeed(int)` chooses the
deterministic random sequence. Each VM host supplies separate global storage;
native globals represent one game per generated module.

`GetColors` returns the fixed 200-int color buffer (0 empty, 1..7 pieces).
`GetOpacity` returns the parallel 200-float alpha buffer (ghost 0.25, solid 1).
Index is `y*10+x`; HUD fields hold score, lines, level, next, pause and game-over.
These are borrowed addresses valid while the host/module storage lives.
Drawing is a snapshot operation: a renderer/input frontend is still needed to
show it in a window. This example does not call nonexistent renderer APIs.

The explicit board (200 ints) and bag (7 ints) use the program-shared allocator.
Make releases previous allocations before rebuilding; Destroy accepts an
already-empty game. Typed buffer reads/writes copy one element; clearing uses
memset with byte 0. No native template-array ABI is assumed.

Run `Tests/HLTetris/Run.cmd` (or `Tests/RunHLTetrisTests.cmd`) from a Visual Studio
C++ tools environment. It checks source round-trip, both lowering modes, actual
VM gameplay and emitted C++ execution. Assembly/C++ outputs live in the ignored
test bin directory, not Content. Old examples remain exact `.txt` regression
fixtures under `Tests/Reference/Legacy`.

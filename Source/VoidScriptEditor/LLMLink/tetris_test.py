"""Test-only evaluator of the example's ASM, not the engine interpreter."""
from pathlib import Path
import random
import re
from client import Client

here = Path(__file__).parent
fixture = here.parents[2] / "Tests/Reference/Legacy/Examples/Tetris.VoidScript.txt"
raw = fixture.read_bytes()
source = raw.decode("utf-8")


class Ref:
    def __init__(self, table, key):
        self.table, self.key = table, key

    def get(self):
        value = self.table[self.key]
        return value.get() if isinstance(value, Ref) else value

    def set(self, value):
        current = self.table.get(self.key)
        if isinstance(current, Ref):
            current.set(value)
        else:
            self.table[self.key] = value


class Frame:
    def __init__(self, vm, args):
        self.vm, self.slots = vm, args

    def ref(self, token):
        if token in self.slots or re.fullmatch(r"r\d+", token):
            return Ref(self.slots, token)
        assert token in self.vm.fields, ("Unknown writable operand", token)
        return Ref(self.vm.fields, token)

    def get(self, token):
        if token in self.slots or token in self.vm.fields:
            return self.ref(token).get()
        if re.fullmatch(r"r\d+", token):
            raise AssertionError(("Uninitialized register", token))
        if token.endswith("f") and not token.lower().startswith("0x"):
            return float(token[:-1])
        return int(token, 0)


class Game:
    def __init__(self, functions, seed=7):
        self.functions = functions
        self.fields = {}
        for kind, size, name, default in re.findall(r"^\s*(int|float)(?:\[(\d+)\])?\s+(\w+)(?:\s*=\s*([^;]+))?;\s*$", source, re.M):
            self.fields[name] = [0] * int(size) if size else (float(default.rstrip("f")) if kind == "float" else int(default or "0"))
        self.rng = random.Random(seed)
        self.keys, self.cells = set(), []
        self.frames = 0
        self.hud = None
        self.budget = 0

    def call(self, name, *args):
        params = self.functions[name][0]
        inputs = iter(args)
        outputs, actual = {}, []
        for direction, by_ref, param in params:
            if direction == "out":
                actual.append(Ref(outputs, param))
            else:
                actual.append(next(inputs))
        assert next(inputs, None) is None
        self.budget = 2_000_000  # Test hang detection only; not generated game code.
        self.invoke(name, actual)
        return tuple(outputs[param] for direction, _, param in params if direction == "out")

    def invoke(self, name, args):
        params, code, labels = self.functions[name]
        assert len(params) == len(args), (name, args)
        slots = {param: value for (_, _, param), value in zip(params, args)}
        frame = Frame(self, slots)
        pc = 0
        while pc < len(code):
            self.budget -= 1
            assert self.budget > 0, ("Test step limit", name, pc)
            op, operands = code[pc]
            pc += 1
            read = frame.get
            write = lambda target, value: frame.ref(target).set(value)
            if op in ("load", "move"):
                write(operands[0], read(operands[1]))
            elif op == "store":
                write(operands[1], read(operands[0]))
            elif op == "ret":
                return
            elif op == "jump":
                if len(operands) == 1 or read(operands[0]):
                    pc = labels[operands[-1]]
            elif op == "select":
                index = read(operands[0])
                assert isinstance(index, int) and 0 <= index < len(operands) - 2
                write(operands[1], read(operands[index + 2]))
            elif op == "call":
                target, *values = operands
                if target.startswith(("TetrisHost.", "TetrisBuffer.")):
                    self.host(target, values, frame)
                else:
                    callee = self.functions[target][0]
                    assert len(callee) == len(values), (target, values)
                    self.invoke(target, [frame.ref(value) if direction == "out" or by_ref else read(value) for (direction, by_ref, _), value in zip(callee, values)])
            else:
                a, b = read(operands[1]), read(operands[2])
                if op == "add": value = a + b
                elif op == "sub": value = a - b
                elif op == "mul": value = a * b
                elif op == "div": value = int(a / b) if isinstance(a, int) and isinstance(b, int) else a / b
                elif op == "rem": value = a - int(a / b) * b
                elif op == "min": value = min(a, b)
                elif op == "max": value = max(a, b)
                elif op == "and": value = a & b
                elif op == "xor": value = a ^ b
                elif op == "lshift": value = a << b
                elif op == "equal": value = int(a == b)
                elif op == "lthan": value = int(a < b)
                elif op == "gthan": value = int(a > b)
                elif op == "gtequal": value = int(a >= b)
                else: raise AssertionError(("Unsupported test instruction", op))
                write(operands[0], value)

    def host(self, name, args, frame):
        get = lambda i: frame.get(args[i])
        put = lambda i, value: frame.ref(args[i]).set(value)
        if name == "TetrisBuffer.Fill":
            data, count, value = get(0), get(1), get(2)
            assert 0 <= count <= len(data)
            data[:count] = [value] * count
        elif name == "TetrisBuffer.Read":
            data, index = get(0), get(1)
            assert isinstance(index, int) and 0 <= index < len(data)
            put(2, data[index])
        elif name == "TetrisBuffer.Write":
            data, index = get(0), get(1)
            assert isinstance(index, int) and 0 <= index < len(data)
            data[index] = get(2)
        elif name == "TetrisHost.Random":
            put(1, self.rng.randrange(get(0)))
        elif name == "TetrisHost.Pressed":
            key = get(0)
            put(1, int(key in self.keys))
            self.keys.discard(key)
        elif name == "TetrisHost.BeginFrame":
            self.cells = []
        elif name == "TetrisHost.Cell":
            x, y, color, alpha = [get(i) for i in range(4)]
            assert 0 <= x < 10 and 0 <= y < 20 and 0 <= color <= 7 and 0 <= alpha <= 1
            self.cells.append((x, y, color, alpha))
        elif name == "TetrisHost.Hud":
            self.hud = tuple(get(i) for i in range(6))
        elif name == "TetrisHost.EndFrame":
            self.frames += 1
        else:
            raise AssertionError(("Unknown host call", name))


def parse_function(text):
    match = re.search(r"\basm\s+(\w+)\s*\((.*?)\)\s*(?:pure\s*)?\{(.*)\}\s*$", text, re.S)
    assert match, text
    name, signature, body = match.groups()
    params = []
    for param in signature.split(","):
        if param.strip():
            parts = param.strip().split()
            params.append((parts[0], "&" in param, parts[-1]))
    code, labels = [], {}
    body = re.sub(r"//[^\r\n]*", "", body)
    for line in body.splitlines():
        line = line.strip()
        if not line: continue
        if line.endswith(":"):
            label = line[:-1]
            assert label not in labels
            labels[label] = len(code)
        else:
            assert line.endswith(";"), line
            parts = line[:-1].split(None, 1)
            code.append((parts[0], [value.strip() for value in parts[1].split(",")] if len(parts) == 2 else []))
    return name, (params, code, labels)


with Client([str(here / "bin" / "LLMLink.exe")]) as client:
    result = client.call("source.generate", {"source": source})
    assert result["ok"] and result["diagnostics"] == [] and result["source"] == source, result
    assert client.call("graph.open", {"source": source})["ok"]
    members = client.call("graph.members", {"owner": "TetrisGame"})["members"]
    names = [m["name"] for m in members if m["kind"] == "node"]
    functions = {}
    for name in names:
        built = client.call("node.build", {"source": source, "declaration": "TetrisGame." + name})
        assert built["ok"] and built["source"] in source, built
        if re.search(r"\basm\s+", built["source"]):
            key, function = parse_function(built["source"])
            functions[key] = function
    assert len(functions) == 14, functions.keys()
    client.call("shutdown")

game = Game(functions)
game.call("Reset")
assert not any(game.fields["board"]) and game.fields["gameOver"] == 0
assert 0 <= game.fields["piece"] < 7 and 0 <= game.fields["nextPiece"] < 7
for kind in range(7):
    original = None
    for rotation in range(4):
        cells = [game.call("Block", kind, rotation, i) for i in range(4)]
        assert len(set(cells)) == 4 and all(0 <= x < 4 and 0 <= y < 4 for x, y in cells)
        if original is None: original = cells
        if kind == 1: assert cells == original
    assert game.call("CanPlace", kind, 0, -4, 0) == (0,)
    assert game.call("CanPlace", kind, 0, 3, 20) == (0,)
    assert game.call("CanPlace", kind, 0, 3, -4) == (1,)
game.fields["bagIndex"] = 7
bag = [game.call("DrawFromBag")[0] for _ in range(28)]
assert all(sorted(bag[start:start + 7]) == list(range(7)) for start in range(0, 28, 7))

# Collision and rejected movement preserve state.
game.fields.update(piece=1, rotation=0, x=3, y=5)
game.fields["board"][5 * 10 + 4] = 3
assert game.call("CanPlace", 1, 0, 3, 5) == (0,)
game.fields["board"][5 * 10 + 4] = 0
assert game.call("CanPlace", 1, 0, 3, 5) == (1,)
while game.call("Move", -1, 0) == (1,): pass
old_x = game.fields["x"]
assert game.call("Move", -1, 0) == (0,) and game.fields["x"] == old_x

# A vertical I against the left wall needs the +2 horizontal kick.
game.fields.update(piece=0, rotation=1, x=-2, y=3)
assert game.call("CanPlace", 0, 1, -2, 3) == (1,)
assert game.call("Rotate") == (1,) and game.fields["rotation"] == 2 and game.fields["x"] == 0

game.call("Reset")
game.fields.update(piece=1, rotation=0, x=3, y=-2)
game.call("HardDrop")
assert sum(value != 0 for value in game.fields["board"]) == 4
assert game.fields["score"] == 40

for count, points in [(1, 100), (2, 300), (3, 500), (4, 800)]:
    game.call("Reset")
    game.fields["board"][(20 - count) * 10:] = [1] * (count * 10)
    assert game.call("ClearLines") == (count,)
    assert not any(game.fields["board"]) and game.fields["score"] == points and game.fields["lines"] == count
game.call("Reset")
game.fields["board"][180] = 3
game.fields["board"][190:] = [1] * 10
assert game.call("ClearLines") == (1,)
assert game.fields["board"][190] == 3 and sum(game.fields["board"]) == 3
game.call("Reset")
game.fields["lines"] = 9
game.fields["board"][190:] = [1] * 10
game.call("ClearLines")
assert game.fields["lines"] == 10 and game.fields["level"] == 1 and game.fields["score"] == 100
game.fields["board"][190:] = [1] * 10
game.call("ClearLines")
assert game.fields["score"] == 300

game.call("Reset")
game.fields.update(piece=1, rotation=0, x=3, y=-1)
before = game.fields["board"][:]
game.call("Lock")
assert game.fields["gameOver"] == 1 and game.fields["board"] == before
game.keys = {6}
game.call("Update", 0.016)
assert game.fields["gameOver"] == 0 and not any(game.fields["board"])
game.keys = {5}
game.call("Update", 0.2)
old_y = game.fields["y"]
for _ in range(5): game.call("Update", 0.2)
assert game.fields["paused"] == 1 and game.fields["y"] == old_y
game.keys = {5}
game.call("Update", 0.0)
assert game.fields["paused"] == 0
for _ in range(4): game.call("Update", 0.2)
assert game.fields["y"] == old_y + 1
game.keys = {3}
game.call("Update", 0.016)
assert game.fields["score"] == 1
game.call("Render")
assert game.frames == 1 and len(game.cells) >= 204 and game.hud[0] == 1

# Long deterministic input sequence, checked buffer accesses and render bounds.
game.call("Reset")
game.keys = {4, 3}
game.call("Update", 0.016)
assert 3 in game.keys and game.fields["score"] == 40
assert sum(value != 0 for value in game.fields["board"]) == 4
# Hard-drop returns before polling soft drop or advancing the new piece.
inputs = random.Random(123)
for tick in range(500):
    game.keys = {6} if game.fields["gameOver"] else ({inputs.randrange(5)} if inputs.random() < 0.3 else set())
    game.call("Update", 0.1)
    assert len(game.fields["board"]) == 200 and all(0 <= cell <= 7 for cell in game.fields["board"])
    if tick % 25 == 0: game.call("Render")
assert fixture.read_bytes() == raw
print("TETRIS_PASS: 14 gameplay ASM functions; source round trips; seven-bag; all pieces/rotations; collision/kicks; drops; 1-4 line clears; scoring/levels; top-out; pause/restart; gravity; render bounds; 500-frame sequence")

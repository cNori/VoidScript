"""Exercise the actual generator in a persistent LLMLink subprocess."""
from pathlib import Path
from client import Client

here = Path(__file__).parent
with Client([str(here / "bin" / "LLMLink.exe")]) as client:
    code = "// preserved\r\nlibrary Math {\r\n\t[Definition] node Add([Parameter] in int a, in int b = 2, out int value) {}\r\n}\r\n"
    for source in [code, "", "// comment\n", 'graph G { int x; }\r\n// end', 'graph G {\n\t// 🚀\n}\n']:
        result = client.call("source.generate", {"source": source})
        assert result["ok"] and result["source"] == source, result
    result = client.call("source.generate", {"source": "graph Broken {"})
    assert not result["ok"] and result["source"] == "graph Broken {" and result["diagnostics"], result
    base = {"source": code, "declaration": "Math.Add", "inputs": {"a": "1"}}
    built = client.call("node.build", base)
    assert built["ok"] and built["source"].lstrip().startswith("[Definition] node Add("), built
    assert "[Parameter] in int a" in built["source"] and "out int value" in built["source"], built
    for definition in ["asm A(in int a, out int b) pure { load r0, a; store r0, b; }", "event E(in int a);", "macro M(in exec execute, out exec done) { execute: { goto done; } }"]:
        name = {"asm": "A", "event": "E", "macro": "M"}[definition.split()[0]]
        built = client.call("node.build", {"source": definition, "declaration": name})
        assert built["ok"] and built["source"] == definition, built
    multiline = "// docs\r\n[One] // keep this\r\n[Two]\r\nnode Multi(\r\n\tin int a, // parameter comment\r\n\tout int b\r\n)\r\n{\r\n}\r\n"
    built = client.call("node.build", {"source": multiline, "declaration": "Multi"})
    assert built["ok"] and built["source"] == multiline, built
    result = client.call("node.generate", base)
    assert result["ok"] and result["source"] == "Math.Add(1, 2);", result
    named = dict(base, name="add0", attributes="[Position(10, 20), Custom]", pinAttributes={"a": "[Route(3, 4)]"})
    result = client.call("node.generate", named)
    assert result["ok"] and result["source"] == "[Position(10, 20), Custom] node add0 = Math.Add([Route(3, 4)] 1, 2);", result
    generated = result["source"]
    composed = code + "node Test() {\n    " + generated + "\n}\n"
    result = client.call("source.generate", {"source": composed})
    assert result["ok"] and result["source"] == composed, result
    for patch, expected in [
        ({"inputs": {}}, "Missing input"),
        ({"name": "bad name"}, "Invalid call"),
        ({"declaration": "Missing"}, "not found"),
        ({"inputs": {"a": 1}}, "strings"),
        ({"pinAttributes": {"value": "[Route(0)]"}}, "Output pin"),
        ({"attributes": "[Broken"}, "attributes"),
    ]:
        result = client.call("node.generate", dict(base, **patch))
        assert not result["ok"] and expected in result["error"], result
    arrays = "node Read(in int[2,3] grid, out int result) {}"
    result = client.call("node.generate", {"source": arrays, "declaration": "Read", "inputs": {"grid": "[[1,2,3],[4,5,6]]"}})
    assert result["ok"] and result["source"] == "Read([[1,2,3],[4,5,6]]);", result
    # A default itself may carry metadata; generation must preserve its tokens.
    result = client.call("node.generate", {"source": "node N(in int a = [Default] Foo(), out int b) {}", "declaration": "N"})
    assert result["ok"] and "[Default] Foo()" in result["source"], result
    result = client.call("source.generate", {"source": code})
    assert result["ok"] and result["diagnostics"] == [], result
    fixture = here.parents[2] / "Tests/Reference/Legacy/NodeTest.VoidScript.txt"
    if fixture.exists():
        original = fixture.read_bytes().decode("utf-8-sig")
        result = client.call("source.generate", {"source": original})
        assert result["ok"] and result["source"] == original, result
    client.call("shutdown")
print("PASS: LLMLink generator calls, defaults, attributes, arrays, source preservation, errors and recovery")

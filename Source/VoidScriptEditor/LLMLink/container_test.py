from pathlib import Path
from client import Client

here = Path(__file__).parent
source = """struct Data { int x; float[2,3] grid; }
enum Index { A = 0, B }
enum Weight : float { Low = 0.5f, High = 1.0f }
library Core : global { int counter; node Add(in int x, out int value) {} node Run() {} }
"""
with Client([str(here / "bin" / "LLMLink.exe")]) as client:
    reply = client.call("graph.open", {"source": source})
    assert reply["ok"] and reply["source"] == source, reply
    assert [m["kind"] for m in client.call("graph.members", {"owner": "Data"})["members"]] == ["variable", "variable"]
    assert [m["type"] for m in client.call("graph.members", {"owner": "Index"})["members"]] == ["int", "int"]
    assert [m["type"] for m in client.call("graph.members", {"owner": "Weight"})["members"]] == ["float", "float"]
    assert [m["kind"] for m in client.call("graph.members", {"owner": "Core"})["members"]] == ["variable", "node", "node"]
    reply = client.call("graph.addNode", {"owner": "Core.Run", "declaration": "Core.Add", "name": "call0", "inputs": {"x": "3"}})
    assert reply["ok"], reply
    generated = client.call("graph.generate")
    assert generated["ok"] and "node call0 = Core.Add(3);" in generated["source"], generated
    for invalid in [
        "struct S { node F() {} }", "struct S { int P { get; } }",
        "enum E : Wildcard { A }", "enum E : Data { A }", "enum E : int[2] { A }",
        "library L { int P { get; } }", "library L { graph G {} }",
    ]:
        reply = client.call("graph.open", {"source": invalid})
        assert not reply["ok"] and reply["diagnostics"], reply
        assert client.call("graph.generate")["source"] == generated["source"]
    result = client.call("source.generate", {"source": generated["source"]})
    assert result["ok"] and result["source"] == generated["source"], result
    client.call("shutdown")
print("PASS: LLMLink struct/enum/library inspection, function construction, invalid member rejection and source round trip")

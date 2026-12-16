"""Large source-model fixture checks through a persistent LLMLink connection."""
from pathlib import Path
import hashlib
from client import Client

here = Path(__file__).parent
fixture = here.parents[2] / "Tests/Reference/Legacy/Tests/AllFeatures.VoidScript.txt"
raw = fixture.read_bytes()
source = raw.decode("utf-8")
with Client([str(here / "bin" / "LLMLink.exe")]) as client:
    def call(method, **params):
        reply = client.call(method, params)
        assert reply["ok"], (method, reply)
        return reply

    for variant in [source, source.replace("\r\n", "\n"), source.replace("\r\n", "\r"), source.rstrip("\r\n")]:
        result = call("source.generate", source=variant)
        assert result["diagnostics"] == [] and result["source"] == variant
    call("graph.open", source=source)
    worker = call("graph.members", owner="Worker")["members"]
    assert len(worker) == 31, len(worker)
    assert {m["kind"] for m in worker} == {"variable", "property", "node", "event", "container"}
    assert {m["access"] for m in worker} == {"public", "private", "protected", "internal"}
    stress = call("graph.members", owner="StressGraph")["members"]
    assert len(stress) == 128 and sum(m["kind"] == "node" for m in stress) == 64
    arithmetic = call("graph.members", owner="Arithmetic")["members"]
    assert len(arithmetic) == 8, arithmetic
    assert [m["kind"] for m in call("graph.members", owner="IWorker")["members"]] == ["event", "property", "property", "event"]
    for target in ["Arithmetic.Add", "Arithmetic.Assign", "Arithmetic.Pair", "Arithmetic.Twice", "Arithmetic.Print", "Arithmetic.Trace", "FlowControl.Branch", "FlowControl.Sequence", "FlowControl.Loop", "Worker.Update", "Worker.InspectInputs", "Worker.Count.get", "Worker.Count.set", "IWorker.Count.get", "IWorker.Count.set", "Worker.CpuWork", "Worker.GpuWork", "Worker.Background", "AssemblyNode", "AddPair"] + [f"StressGraph.Step{i}" for i in range(64)]:
        built = call("node.build", source=source, declaration=target)
        assert built["diagnostics"] == [] and built["source"] in source, target
    # Construct/edit a new call in a large existing graph; this checks the model
    # and generator rather than merely returning untouched input text.
    call("graph.addNode", owner="StressGraph.Step0", declaration="Arithmetic.Add", name="constructed", inputs={"A": "x", "B": "5"}, attributes="[Position(2,3)]", pinAttributes={"A": "[Route(4,5)]"})
    generated = call("graph.generate")["source"]
    assert "[Position(2,3)] node constructed = Arithmetic.Add([Route(4,5)] x, 5);" in generated
    assert generated.count("node constructed =") == 1
    assert call("graph.generate")["source"] == generated
    assert call("source.generate", source=generated)["source"] == generated
    call("graph.removeNode", owner="StressGraph.Step0", node="constructed")
    assert "node constructed =" not in call("graph.generate")["source"]
    # Negative cases are separate from the passing fixture.
    invalid_cases = [
        "struct S { node F() {} }", "struct S { int P { get; } }",
        "struct S { int value }", "struct S { struct Nested {} }",
        "interface I { int field; }", "interface I { node F() {} }",
        "interface I { asm F() {} }", "interface I { macro F() {} }",
        "interface I { event F() {} }", "interface I { int P { get {} } }",
        "library L { int P { get; } }", "library L { graph Nested {} }",
        "enum E : Wildcard { A }", "enum E : UserType { A }", "enum E : int[2] { A }",
        "enum E : int& { A }", "enum E : { A }", "enum E { node F() {} }",
        "graph G { int P {} }", "graph G { int P { get; get; } }",
        "graph G { int P { get => 1; } }", "node F(int missingDirection) {}",
        "[] graph EmptyAttribute {}", "[Broken graph G {}", "graph MissingClose {",
    ]
    for invalid in invalid_cases:
        result = client.call("source.generate", {"source": invalid})
        assert not result["ok"] and result["diagnostics"] and result["source"] == invalid, invalid
    assert call("source.generate", source=source)["diagnostics"] == []
    client.call("shutdown")
assert fixture.read_bytes() == raw
print(f"FEATURE_SUITE_PASS {len(source.splitlines())} lines; {len(raw)} bytes; 84 node/accessor builds; 25 negative cases; exact round trips and graph edits")
print("SHA256", hashlib.sha256(raw).hexdigest())

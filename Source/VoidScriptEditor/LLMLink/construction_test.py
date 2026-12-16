"""Construct an in-memory node body through LLMLink; no project writes."""
from pathlib import Path
from client import Client

here = Path(__file__).parent
with Client([str(here / "bin" / "LLMLink.exe")]) as client:
    def call(method, **params):
        reply = client.call(method, params)
        assert reply["ok"], (method, reply)
        return reply

    assert not client.call("graph.generate")["ok"]
    call("graph.open", source="")
    call("graph.declare", source="node Add(in int a, in int b = 2, out int value) pure {}")
    call("graph.declare", source="node Assign(in int& target, in int value) {}")
    call("graph.declare", source="node Compute(in int x, out int result) {}")
    assert not client.call("graph.declare", {"source": "node Compute() {}"})["ok"]
    first = call("graph.addNode", owner="Compute", declaration="Add", name="sum", inputs={"a": "x"}, attributes="[Position(10,20)]")
    assert first["name"] == "sum"
    call("graph.addNode", owner="Compute", declaration="Assign", name="write", inputs={"target": "result", "value": "sum.value"})
    # Unknown pins and duplicate names must not append partially configured nodes.
    assert not client.call("graph.addNode", {"owner": "Compute", "declaration": "Add", "name": "bad", "inputs": {"typo": "1"}})["ok"]
    assert not client.call("graph.addNode", {"owner": "Compute", "declaration": "Add", "name": "sum"})["ok"]
    state = call("graph.inspect", owner="Compute")
    assert [node["name"] for node in state["nodes"]] == ["sum", "write"], state
    assert state["nodes"][0]["pins"][0]["expression"] == "x"
    assert state["nodes"][0]["attributesCount"] == 1
    call("graph.setInput", owner="Compute", node="sum", pin="b", expression="7")
    call("graph.setAttributes", owner="Compute", node="sum", pin="a", attributes="[Route(3,4)]")
    assert not client.call("graph.setInput", {"owner": "Compute", "node": "sum", "pin": "value", "expression": "9"})["ok"]
    built = call("graph.generate")["source"]
    assert "[Position(10,20)] node sum = Add([Route(3,4)] x, 7);" in built, built
    assert "node write = Assign(result, sum.value);" in built, built
    assert "node Compute(in int x, out int result) {" in built, built
    assert call("graph.generate")["source"] == built
    # Existing source-backed layout survives a round trip after construction.
    assert call("source.generate", source=built)["source"] == built
    call("graph.setInput", owner="Compute", node="sum", pin="b", expression="8")
    changed = call("graph.generate")["source"]
    assert " x, 8);" in changed and " x, 7);" not in changed, changed
    assert changed.count("node sum =") == 1
    # Invalid attributes and invalid document replacement preserve the session.
    assert not client.call("graph.setAttributes", {"owner": "Compute", "node": "sum", "attributes": "[Broken"})["ok"]
    assert not client.call("graph.open", {"source": "graph Broken {"})["ok"]
    assert call("graph.generate")["source"] == changed
    call("graph.removeNode", owner="Compute", node="write")
    assert "node write =" not in call("graph.generate")["source"]
    call("graph.removeNode", owner="Compute", node="sum")
    assert not call("graph.inspect", owner="Compute")["nodes"]
    assert "node sum =" not in call("graph.generate")["source"]
    # Incomplete construction is allowed, but generation reports missing inputs.
    pending = call("graph.addNode", owner="Compute", declaration="Add")
    assert pending["name"].startswith("node")
    incomplete = client.call("graph.generate")
    assert not incomplete["ok"] and "Missing input" in incomplete["error"], incomplete
    call("graph.setInput", owner="Compute", node=pending["name"], pin="a", expression="3")
    assert "Add(3, 2);" in call("graph.generate")["source"]
    call("graph.open", source="node Fresh() {}")
    assert not call("graph.inspect", owner="Fresh")["nodes"]
    assert call("graph.generate")["source"] == "node Fresh() {}"
    client.call("shutdown")
print("PASS: LLMLink declaration/add/inspect/edit/remove/generate, persistent state, defaults, attributes, failures and recovery")

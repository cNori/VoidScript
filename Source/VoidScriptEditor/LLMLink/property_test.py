from pathlib import Path
from client import Client

here = Path(__file__).parent
with Client([str(here / "bin" / "LLMLink.exe")]) as client:
    source = """graph Player : Script
{
public:
    int field;
    int Health
    {
        get { }
        private set { }
    }
    node Update() {}
protected:
    float ReadOnly { get; }
internal:
    int hidden;
}
node Use(in int value) {}
"""
    reply = client.call("graph.open", {"source": source})
    assert reply["ok"] and reply["source"] == source, reply
    reply = client.call("graph.members", {"owner": "Player"})
    assert reply["ok"], reply
    members = reply["members"]
    assert [(m["name"], m["kind"], m["access"]) for m in members] == [
        ("field", "variable", "public"), ("Health", "property", "public"),
        ("Update", "node", "public"), ("ReadOnly", "property", "protected"),
        ("hidden", "variable", "internal"),
    ], members
    assert members[1]["get"] and members[1]["set"] and not members[3]["set"]
    reply = client.call("graph.addNode", {"owner": "Player.Health.set", "declaration": "Use", "name": "write", "inputs": {"value": "value"}})
    assert reply["ok"], reply
    generated = client.call("graph.generate")
    assert generated["ok"] and "node write = Use(value);" in generated["source"], generated
    assert "private set" in generated["source"] and "node set" not in generated["source"], generated
    assert client.call("source.generate", {"source": generated["source"]})["ok"]
    assert client.call("graph.generate")["source"] == generated["source"]
    built = client.call("node.build", {"source": source, "declaration": "Player.Health.get"})
    assert built["ok"] and built["source"].strip() == "get { }", built
    auto = client.call("graph.addNode", {"owner": "Player.ReadOnly.get", "declaration": "Use", "inputs": {"value": "1"}})
    assert not auto["ok"] and "Automatic" in auto["error"], auto
    invalid = client.call("graph.open", {"source": "graph G { int P { get; get; } }"})
    assert not invalid["ok"] and invalid["diagnostics"], invalid
    assert client.call("graph.generate")["source"] == generated["source"]
    client.call("shutdown")
print("PASS: LLMLink scoped graph member inspection and property accessor construction/build/generation")

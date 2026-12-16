from pathlib import Path
from client import Client

here = Path(__file__).parent
source = "interface I { public: event Tick(in int value); float Health { get; set; } }"
with Client([str(here / "bin" / "LLMLink.exe")]) as client:
    result = client.call("graph.open", {"source": source})
    assert result["ok"] and result["source"] == source, result
    result = client.call("graph.members", {"owner": "I"})
    assert result["ok"] and len(result["members"]) == 2, result
    assert result["members"][0]["kind"] == "event", result
    assert result["members"][1]["kind"] == "property", result
    for name in ("I.Tick", "I.Health.get", "I.Health.set"):
        result = client.call("node.build", {"source": source, "declaration": name})
        assert result["ok"] and result["source"] in source, result
    for invalid in ["interface I { node F() {} }", "interface I { event F() {} }", "interface I { int x; }", "interface I { int P { get {} } }"]:
        result = client.call("graph.open", {"source": invalid})
        assert not result["ok"] and result["diagnostics"], result
        assert client.call("graph.generate")["source"] == source
    client.call("shutdown")
print("PASS: LLMLink interface signatures, member inspection, accessor builds and invalid member rejection")

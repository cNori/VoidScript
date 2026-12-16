from pathlib import Path
from client import Client

here = Path(__file__).parent
source = """library Integers : global {
    node Pick(in int value, out int result) {}
    event Best(in int value);
    event Edit(in int& target);
    event Optional(in int value = 1);
    event Tied(in int value);
    event Overload(in int value);
    event Overload(in float value);
}
library Floats : global {
    node Pick(in float value, out float result) {}
    event Best(in Wildcard value);
    event Tied(in int value);
}
library Hidden { event Local(); }
node Main() {}
"""
with Client([str(here / "bin" / "LLMLink.exe")]) as client:
    def resolve(name, arguments):
        return client.call("node.resolve", {"source": source, "declaration": name, "arguments": arguments})

    assert resolve("Pick", ["int"])["qualifiedName"] == "Integers.Pick"
    assert resolve("Pick", ["float"])["qualifiedName"] == "Floats.Pick"
    assert resolve("Best", ["int"])["qualifiedName"] == "Integers.Best"
    assert resolve("Best", ["float"])["qualifiedName"] == "Floats.Best"
    assert resolve("Optional", [])["ok"]
    assert resolve("Tied", ["int"])["status"] == "ambiguous"
    assert resolve("Integers.Tied", ["int"])["ok"]
    assert resolve("Local", [])["status"] == "not_found"
    assert resolve("Hidden.Local", [])["ok"]
    assert resolve("Pick", ["double"])["status"] == "no_matching_overload"
    assert resolve("Edit", ["int"])["status"] == "no_matching_overload"
    assert resolve("Edit", [{"type": "int", "lvalue": True}])["ok"]
    assert resolve("Edit", [{"type": "int", "lvalue": True, "readonly": True}])["status"] == "no_matching_overload"
    assert resolve("Integers.Overload", ["int"])["ok"] and resolve("Integers.Overload", ["float"])["ok"]
    generated = client.call("node.generate", {"source": source, "declaration": "Pick", "arguments": ["float"], "inputs": {"value": "1.0f"}, "name": "pick0"})
    assert generated["ok"] and generated["source"] == "node pick0 = Pick(1.0f);", generated
    no_types = client.call("node.generate", {"source": source, "declaration": "Pick", "inputs": {"value": "1"}})
    assert not no_types["ok"] and "Ambiguous" in no_types["error"], no_types
    assert client.call("graph.open", {"source": source})["ok"]
    added = client.call("graph.addNode", {"owner": "Main", "declaration": "Pick", "arguments": ["int"], "name": "choice", "inputs": {"value": "7"}})
    assert added["ok"], added
    graph = client.call("graph.generate")
    assert graph["ok"] and "node choice = Pick(7);" in graph["source"], graph
    bad = client.call("source.generate", {"source": "library Bad : other {}"})
    assert not bad["ok"] and bad["diagnostics"], bad
    client.call("shutdown")
print("GLOBAL_LOOKUP_PASS: imports, qualified names, typed overloads, defaults, wildcards, references, ambiguity and call construction")

from pathlib import Path
from client import Client

here = Path(__file__).parent
with Client([str(here / "bin" / "LLMLink.exe")]) as client:
    for source, mode, count_in, count_out in [
        ("asm Test(in int x, out int y) { ret; }", "implicit", 0, 0),
        ("asm Test(in int x, out int y) pure { ret; }", "pure", 0, 0),
        ("asm Test(in exec start, in int x, out exec finished) { start: jump finished; ret; }", "explicit", 1, 1),
        ("macro Test(in exec enter, in int x, out exec[Count] next) {}", "explicit", 1, 1),
    ]:
        result = client.call("node.resolve", {"source": source, "declaration": "Test", "arguments": ["int"]})
        assert result["ok"], result
        candidate = result["candidates"][0]
        assert (candidate["execution"], candidate["execInputs"], candidate["execOutputs"]) == (mode, count_in, count_out), result
        built = client.call("node.build", {"source": source, "declaration": "Test"})
        assert built["ok"] and built["source"] == source, built
    for source in ["asm A(in exec start) {}", "asm A(out exec end) {}", "macro M(in exec start) {}", "macro M(out exec[Count] next) {}"]:
        result = client.call("source.generate", {"source": source})
        assert not result["ok"] and result["source"] == source and result["diagnostics"], result
        assert "at least one" in result["diagnostics"][0], result
    client.call("shutdown")
print("EXECUTION_PINS_LINK_PASS: explicit exec pairs, no injected defaults, implicit non-pure and pure modes")

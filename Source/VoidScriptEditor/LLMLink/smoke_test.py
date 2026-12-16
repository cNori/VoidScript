import json
from pathlib import Path
import subprocess
from client import Client

exe = str(Path(__file__).parent / "bin" / "LLMLink.exe")

def packet(value):
    return b"VECommand:" + json.dumps(value).encode() + b"\n"

def request(i, method, params=None):
    return dict(jsonrpc="2.0", id=i, method=method, params={} if params is None else params)

messages = [
    b"ignored log line\n",
    b"VECommand:{bad json}\n",
    packet(request(1, "ping")),
    packet(request("unicode", "echo", {"text": "A\u00ae\U0001f680\r\n\t\u0000"})),
    packet(request(3, "missing")),
    packet(request(4, "echo", 5)),
    packet(dict(jsonrpc="2.0", method="echo", params={})),
    b'VECommand:{"jsonrpc":"2.0","id":6,"method":"echo","params":{"x":"\\ud800"}}\n',
    packet(request(7, "echo", {"array": [1, False, None, {"x": "y"}]})),
    packet(request(8, "shutdown")),
]
run = subprocess.run([exe], input=b"".join(messages), capture_output=True, timeout=15, check=True)
lines = run.stdout.splitlines()
assert len(lines) == 8, lines
assert all(line.startswith(b"VERresponce:") for line in lines)
responses = [json.loads(line[12:]) for line in lines]
assert responses[0]["error"]["code"] == -32700
assert responses[1]["result"]["protocol"] == "LLMLink"
assert responses[2]["id"] == "unicode"
assert responses[2]["result"]["text"] == "A\u00ae\U0001f680\r\n\t\u0000"
assert responses[3]["error"]["code"] == -32601
assert responses[4]["error"]["code"] == -32602
assert responses[5]["error"]["code"] == -32700
assert responses[6]["result"]["array"] == [1, False, None, {"x": "y"}]
assert responses[7]["result"]["stopped"]
with Client([exe]) as client:
    assert client.call("ping")["version"] == 1
    assert client.call("echo", {"raw_utf8": "\U0001f680"}) == {"raw_utf8": "\U0001f680"}
    assert client.call("shutdown") == {"stopped": True}
print("PASS: framing, persistent client, IDs, Unicode, notifications, errors and shutdown")

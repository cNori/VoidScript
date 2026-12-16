"""Persistent stdio client. Change command to connect to another LLMLink host."""
import json
import subprocess


class Client:
    def __init__(self, command):
        self.process = subprocess.Popen(command, stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE)
        self.next_id = 1

    def call(self, method, params=None):
        request_id = self.next_id
        self.next_id += 1
        request = dict(jsonrpc="2.0", id=request_id, method=method,
                       params={} if params is None else params)
        packet = "VECommand:" + json.dumps(request, ensure_ascii=False) + "\n"
        self.process.stdin.write(packet.encode("utf-8"))
        self.process.stdin.flush()
        while True:
            line = self.process.stdout.readline()
            if not line:
                raise EOFError("LLMLink host closed before replying")
            if not line.startswith(b"VERresponce:"):
                continue
            reply = json.loads(line[len(b"VERresponce:"):])
            if reply.get("id") != request_id:
                raise RuntimeError("Unexpected LLMLink response id")
            if "error" in reply:
                raise RuntimeError(reply["error"])
            return reply["result"]

    def close(self):
        if self.process.poll() is None:
            self.process.stdin.close()
            try:
                self.process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.process.terminate()
                self.process.wait(timeout=5)
        self.process.stdout.close()

    def __enter__(self):
        return self

    def __exit__(self, *args):
        self.close()

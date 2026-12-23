"""Exercise only same-user loopback with a synthetic model and fake server."""
from pathlib import Path
import json
import tempfile
import time
import os
import subprocess
import sys
import socket

exe = Path(sys.argv[1]).resolve()


def call(*args, code=0, stdin=""):
    p = subprocess.run([str(exe), *args, "--json"], input=stdin, env=env, timeout=14,
                       capture_output=True, encoding="utf-8")
    assert p.returncode == code, (args, p.returncode, p.stderr, p.stdout)
    return json.loads(p.stderr if code else p.stdout)


with tempfile.TemporaryDirectory(dir=None if os.name == "nt" else "/tmp") as tmp:
    root = Path(tmp)
    env = dict(os.environ, LLM_STUDIO_HOME=str(root))
    assert not call("daemon", "status")["running"]
    try:
        pid = call("daemon", "start")["pid"]
        assert call("daemon", "start")["pid"] == pid
        assert call("ps")["items"] == []
        call("serve", "missing", "-d", code=4)
        assert call("daemon", "restart")["running"]
        if sys.platform.startswith("linux"):
            weights = root / "fixture.gguf"
            weights.write_bytes(b"fake")
            engine = root / "engines/llama.cpp/llama-server"
            engine.parent.mkdir(parents=True)
            engine.write_text("""#!/usr/bin/env python3
import sys, json, http.server
class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.end_headers()
        self.wfile.write(b'{"data":[{"id":"fixture"}]}')
    def do_POST(self):
        data = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        self.send_response(200)
        self.send_header('Content-Type','text/event-stream')
        self.end_headers()
        text = data['messages'][-1]['content']
        answer = json.dumps({'choices':[{'delta':{'content':text}}]})
        self.wfile.write(('data: '+answer+'\\n\\ndata: [DONE]\\n\\n').encode())
http.server.HTTPServer(('127.0.0.1',int(sys.argv[sys.argv.index('--port')+1])),Handler).serve_forever()
""")
            engine.chmod(0o700)
            with socket.socket() as other:
                other.bind(("127.0.0.1", 0))
                other.listen()
                call("serve", str(weights), "-d", "--port", str(other.getsockname()[1]), code=3)
            first = call("serve", str(weights), "-d")
            assert call("serve", str(weights), "-d")["reused"]
            assert call("run", str(weights), "hello")["answer"] == "hello"
            assert call("run", str(weights), stdin="input")["answer"] == "input"
            second = call("serve", str(weights), "--ctx", "8K", "-d")
            assert second["port"] != first["port"]
            assert len(call("ps")["items"]) == 2
            call("daemon", "stop", code=3)
            call("stop", "--all")
            for _ in range(50):
                if not call("ps")["items"]:
                    break
                time.sleep(.15)
            assert not call("ps")["items"]
    finally:
        if call("ps")["items"]:
            call("stop", "--all")
            time.sleep(1)
        call("daemon", "stop")
    assert not call("daemon", "status")["running"]

"""Exercise only same-user loopback with a synthetic model and fake server."""
from pathlib import Path
import json
import hashlib
import tempfile
import time
import os
import subprocess
import sys
import socket

exe = Path(sys.argv[1]).resolve()


def call(*args, code=0, stdin=""):
    print("checking", args[:2], flush=True)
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
        # A complete .part must be rehashed and published without any network.
        call("doctor", "--fix")
        repo = "fixture/sample-GGUF"
        rev = "1" * 40
        filename = "sample.Q4_K_M.gguf"
        data = b"0123456789abcdef"
        blobs = [{"rfilename": filename, "lfs": {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}}]
        metadata = {"id": repo, "sha": rev, "siblings": blobs}
        url = "https://hf-mirror.com/api/models/" + repo + "?blobs=true"
        cache = root / "cache/metadata" / ("cli-" + hashlib.sha256(url.encode()).hexdigest() + ".json")
        cache.write_text(json.dumps(metadata))
        rows = call("versions", repo, "--offline")["items"]
        assert len(rows) == 1
        identifier = rows[0]["id"]
        assert not call("pull", repo, "--dry-run", "--offline")["proxy"]
        call("config", "set", "models.proxy", "false")
        assert call("pull", repo, "--dry-run", "--proxy", "--offline")["proxy"]
        assert not call("config", "get", "models.proxy")["value"]
        call("config", "set", "models.proxy", "true")
        assert not call("pull", repo, "--dry-run", "--direct", "--offline")["proxy"]
        call("config", "set", "models.proxy", "false")
        call("pull", repo, "--offline", code=5)
        call("pull", repo, "--direct", code=5)
        download = f"https://hf-mirror.com/{repo}/resolve/{rev}/{filename}"
        part = root / "cache/downloads" / (hashlib.sha256(download.encode()).hexdigest() + ".part")
        part.write_bytes(data)
        assert call("pull", repo, "--direct", "--yes")["phase"] == "completed"
        assert (root / "models" / repo / filename).read_bytes() == data
        assert call("inspect", identifier)["id"] == identifier
        assert call("downloads")["items"] == []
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
        alias = sys.argv[sys.argv.index('--alias')+1]
        self.wfile.write(json.dumps({'data':[{'id':alias}]}).encode())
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
            assert call("run", repo, "--offline", "local")["answer"] == "local"
            assert call("run", identifier, "--offline", "more")["answer"] == "more"
            call("stop", "--all")
            for _ in range(50):
                if not call("ps")["items"]:
                    break
                time.sleep(.15)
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

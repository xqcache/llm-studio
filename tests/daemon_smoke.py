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
import http.client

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
        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen()
            port = str(listener.getsockname()[1])
            call("gateway", "start", "--port", port, code=3)

        def api(method, path, payload=None, status=200, **headers):
            connection = http.client.HTTPConnection("127.0.0.1", int(port), timeout=6)
            try:
                connection.request(method, path, json.dumps(payload) if payload else None,
                             {"Content-Type": "application/json", **headers})
                resp = connection.getresponse()
                data = resp.read()
                assert resp.status == status, (resp.status, data)
                return data
            finally:
                connection.close()

        assert call("gateway", "start", "--port", port)["running"]
        assert json.loads(api("GET", "/health"))["status"] == "ok"
        assert not json.loads(api("GET", "/v1/models"))["data"]
        api("GET", "/health", status=403, Host="invalid.example")
        api("GET", "/health", status=403, Origin="https://invalid.example")
        api("POST", "/shutdown", status=404)
        chat = "/v1/chat/completions"
        body = {"model": "fixture", "stream": True, "messages": [{"role": "user", "content": "hello"}]}
        api("POST", chat, body, status=404)
        call("daemon", "stop", code=3)
        assert not call("gateway", "stop")["running"]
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
        # Quantization alone must not silently pick an edition.
        duplicate = dict(blobs[0], rfilename="second.Q4_K_M.gguf")
        cache.write_text(json.dumps(dict(metadata, siblings=blobs + [duplicate])))
        assert len(call("versions", repo, "--offline")["items"]) == 2
        call("pull", repo, "--quant", "Q4_K_M", "--offline", "--dry-run", code=3)
        cache.write_text(json.dumps(metadata))
        plan = call("run", repo, "--dry-run", "--direct")
        assert plan["downloadModel"] and not plan["proxy"] and plan["revision"] == rev
        assert plan["files"][0]["sha256"] == hashlib.sha256(data).hexdigest()
        assert not call("downloads")["items"]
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
        part.write_bytes(b"0" * len(data))
        call("pull", repo, "--direct", "--yes", code=1)
        assert not part.exists()
        assert not call("list")["items"]
        assert call("download", "status", identifier)["phase"] == "失败"
        call("download", "cancel", identifier)
        part.write_bytes(data)
        assert call("pull", repo, "--direct", "--yes")["phase"] == "completed"
        assert (root / "models" / repo / filename).read_bytes() == data
        assert call("inspect", identifier)["id"] == identifier
        assert call("downloads")["items"] == []
        if sys.platform != "win32":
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
            assert call("chat", "list")["items"] == []
            assert not (root / "data/studio.db").exists()
            import pty

            def interact(*flags):
                master, slave = pty.openpty()
                try:
                    proc = subprocess.Popen([str(exe), "run", str(weights), "--offline", *flags],
                                            env=env, stdin=slave, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                    os.write(master, b"one\n/clear\ntwo\n/exit\n")
                    out, err = proc.communicate(timeout=12)
                    assert proc.returncode == 0 and out == b"one\ntwo\n", (out, err)
                finally:
                    os.close(master)
                    os.close(slave)

            interact("--temporary")
            assert call("chat", "list")["items"] == []
            interact()
            sessions = call("chat", "list")["items"]
            assert len(sessions) == 2
            for row in sessions:
                turns = call("chat", "show", row["id"])["items"]
                assert [m["role"] for m in turns] == ["user", "assistant"]
                assert all(m["content"] == row["title"] for m in turns)
            second = call("serve", str(weights), "--ctx", "8K", "-d")
            assert second["port"] != first["port"]
            assert len(call("ps")["items"]) == 2
            call("gateway", "start", "--port", port)
            assert call("gateway", "status")["running"]
            assert first["id"] in {row["id"] for row in json.loads(api("GET", "/v1/models"))["data"]}
            api("POST", chat, body, status=409)
            data = api("POST", chat, dict(body, model=first["id"]))
            assert b"hello" in data and b"[DONE]" in data
            call("gateway", "stop")
            call("daemon", "stop", code=3)
            call("stop", "--all")
            for _ in range(50):
                if not call("ps")["items"]:
                    break
                time.sleep(.15)
            assert not call("ps")["items"]
    finally:
        call("gateway", "stop")
        if call("ps")["items"]:
            call("stop", "--all")
            time.sleep(1)
        call("daemon", "stop")
    assert not call("daemon", "status")["running"]

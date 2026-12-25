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
import shutil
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
    env = dict(os.environ, MODELISLE_HOME=str(root), LLM_STUDIO_HOME=str(root / "unused"))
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
        assert call("pull", repo, "--dry-run", "--offline")["route"] == "system"
        preview = call("run", repo, "--dry-run", "--proxy", "http://127.0.0.1:1", "--tool-proxy", "direct")
        assert preview["route"] == "http://127.0.0.1:1" and preview["toolRoute"] == "direct"
        assert call("pull", repo, "--dry-run", "--offline", "--proxy=socks5://127.0.0.1:2")["route"] == "socks5://127.0.0.1:2"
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
        installed = call("pull", repo, "--direct", "--yes")
        assert installed["phase"] == "completed"
        weight = root / "models" / repo / filename
        assert weight.read_bytes() == data
        for result in [installed, call("download", "status", identifier), call("inspect", identifier),
                       call("pull", repo, "--direct", "--yes")]:
            assert Path(result["directory"]).samefile(weight.parent)
            assert Path(result["weightPath"]).samefile(weight)
            assert result["filePaths"] == [result["weightPath"]]
        assert call("inspect", identifier)["id"] == identifier
        assert not call("check", identifier, "--offline")["available"]
        call("alias", "set", identifier, "sample")
        # A different revision or an alternative edition is not an update to this weight.
        new_rev = "2" * 40
        extra = dict(duplicate, lfs={"size": 3, "sha256": hashlib.sha256(b"new").hexdigest()})
        cache.write_text(json.dumps(dict(metadata, sha=new_rev, siblings=blobs+[extra])))
        check = call("check", "--alias", "sample", "--offline")
        assert check["revision"] == new_rev and check["current"] == rev and not check["available"]
        cache.write_text(json.dumps(dict(metadata, sha=new_rev, siblings=[extra])))
        call("check", identifier, "--offline", code=3)
        changed = dict(extra, rfilename=filename)
        cache.write_text(json.dumps(dict(metadata, sha=new_rev, siblings=[extra, changed])))
        preview = call("update", "--alias", "sample", "--direct", "--dry-run", "--offline")
        assert preview["available"] and preview["changedFiles"] == [filename] and preview["bytes"] == 3
        assert preview["route"] == "direct" and preview["dryRun"]
        batch = call("check", "--all", "--offline", "--direct")["items"]
        assert len(batch) == 1 and batch[0]["status"] == "update" and batch[0]["id"] == identifier
        assert batch[0]["route"] == "direct" and batch[0]["changedFiles"] == [filename]
        call("update", identifier, "--yes", "--offline", code=5)
        assert weight.read_bytes() == data and call("inspect", identifier)["revision"] == rev
        cache.write_text(json.dumps(metadata))
        assert call("downloads")["items"] == []
        weights = root / "fixture.gguf"
        weights.write_bytes(b"fake")
        engine = root / "engines/llama.cpp" / ("llama-server" + exe.suffix)
        engine.parent.mkdir(parents=True)
        shutil.copy2(sys.argv[2], engine)
        with socket.socket() as other:
            other.bind(("127.0.0.1", 0))
            other.listen()
            call("serve", str(weights), "-d", "--port", str(other.getsockname()[1]), code=3)
        assert call("run", repo, "--offline", "local")["answer"] == "local"
        assert call("run", identifier, "--offline", "more")["answer"] == "more"
        call("alias", "set", identifier, "local-demo")
        assert call("run", "--alias", "local-demo", "--offline", "alias")["answer"] == "alias"
        assert call("serve", "--alias", "local-demo", "-d")["modelId"] == identifier
        call("rm", "--alias", "local-demo", "--yes", code=3)
        call("rm", identifier, "--yes", code=3)
        assert (root / "models" / repo / filename).read_bytes() == data
        assert call("serve", identifier, "-d")["reused"]
        assert len(call("ps")["items"]) == 1
        call("stop", "--alias", "local-demo")
        for _ in range(50):
            if not call("ps")["items"]:
                break
            time.sleep(.15)
        assert not call("ps")["items"]
        call("serve", identifier, "-d")
        call("stop", identifier)
        for _ in range(50):
            if not call("ps")["items"]:
                break
            time.sleep(.15)
        assert not call("ps")["items"]
        direct = call("serve", str(root / "models" / repo / filename), "-d")
        call("rm", identifier, "--yes", code=3)
        call("stop", direct["id"])
        for _ in range(50):
            if not call("ps")["items"]:
                break
            time.sleep(.15)
        first = call("serve", str(weights), "-d")
        assert call("serve", str(weights), "-d")["reused"]
        assert call("run", str(weights), "hello")["answer"] == "hello"
        assert call("run", str(weights), stdin="input")["answer"] == "input"
        assert call("chat", "list")["items"] == []
        # The daemon now persists energy and counters here, even without a chat archive.
        import sqlite3
        with sqlite3.connect((root / "data/studio.db").as_uri()+"?mode=ro", uri=True) as db:
            assert db.execute("SELECT COUNT(*) FROM chat_sessions").fetchone()[0] == 0
            assert db.execute("SELECT COUNT(*) FROM chat_messages").fetchone()[0] == 0
        db.close()
        if os.name != "nt":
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
            # Hold a deletion open until a second reply has streamed. Its pending
            # archive write must not recreate the deleted session after commit.
            import select
            master, slave = pty.openpty()
            proc = subprocess.Popen([str(exe), "run", str(weights), "--offline"],
                                    env=env, stdin=slave, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            try:
                os.write(master, b"first\nanother\n")
                prompts = b""
                while prompts.count(b"> ") < 3:
                    assert select.select([proc.stderr], [], [], 8)[0], prompts
                    data = os.read(proc.stderr.fileno(), 4096)
                    assert data, prompts
                    prompts += data
                saved = next(r for r in call("chat", "list")["items"] if r["title"] == "first")
                assert len(call("chat", "show", saved["id"])["items"]) == 4
                with sqlite3.connect(root / "data/studio.db") as db:
                    db.execute("PRAGMA foreign_keys=ON")
                    db.execute("DELETE FROM chat_sessions WHERE id=?", (saved["id"],))
                    os.write(master, b"late\n/exit\n")
                    streamed = b""
                    while b"late" not in streamed:
                        assert select.select([proc.stdout], [], [], 8)[0], streamed
                        data = os.read(proc.stdout.fileno(), 4096)
                        assert data, streamed
                        streamed += data
                db.close()
                proc.communicate(timeout=8)
                assert proc.returncode == 0
                assert call("chat", "list")["items"] == sessions
                call("chat", "show", saved["id"], code=4)
            finally:
                os.close(master)
                os.close(slave)
                if proc.poll() is None:
                    proc.kill()
                    proc.wait()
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
    except Exception:
        for log in (root / "run/logs").glob("*.log"):
            print(log.read_text(errors="replace")[-400:], flush=True)
        raise
    finally:
        call("gateway", "stop")
        if call("ps")["items"]:
            call("stop", "--all")
            time.sleep(1)
        call("daemon", "stop")
    assert not call("daemon", "status")["running"]

"""Shared media IPC, with isolated files and loopback-only test workers."""
import http.client
import json
import os
from pathlib import Path
import shutil
import socket
import sqlite3
import subprocess
import sys
import tempfile
import time

exe, worker = [Path(arg).resolve() for arg in sys.argv[1:3]]


def call(*args, code=0):
    result = subprocess.run([str(exe), *args, "--json"], input="", env=env, timeout=18,
                            capture_output=True, encoding="utf-8")
    assert result.returncode == code, (args, result.returncode, result.stderr, result.stdout)
    return json.loads(result.stderr if code else result.stdout)


def blank_pdf():
    pdf = b"%PDF-1.4\n"
    offsets = []
    for obj in ("/Type /Catalog /Pages 2 0 R", "/Type /Pages /Kids [3 0 R 4 0 R] /Count 2",
                *(["/Type /Page /Parent 2 0 R /Resources <<>> /MediaBox [0 0 100 120]"] * 2)):
        offsets.append(len(pdf))
        pdf += f"{len(offsets)} 0 obj\n<< {obj} >>\nendobj\n".encode()
    start = len(pdf)
    pdf += b"xref\n0 5\n0000000000 65535 f \n"
    for offset in offsets:
        pdf += f"{offset:010d} 00000 n \n".encode()
    return pdf + f"trailer\n<< /Root 1 0 R /Size 5 >>\nstartxref\n{start}\n%%EOF\n".encode()


with tempfile.TemporaryDirectory(dir=None if os.name == "nt" else "/tmp") as tmp:
    root = Path(tmp)
    env = dict(os.environ, MODELISLE_HOME=tmp, LLM_STUDIO_HOME=str(root / "unused"), HF_HUB_OFFLINE="1")
    for key in ("DISPLAY", "WAYLAND_DISPLAY", "QT_QPA_PLATFORM"):
        env.pop(key, None)
    call("doctor", "--fix")
    for tool in ("images/sd/sd-server", "llama.cpp/llama-server"):
        dest = root / "engines" / (tool + exe.suffix)
        dest.parent.mkdir(exist_ok=True, parents=True)
        shutil.copy(worker, dest)
    config = root / ("config/windows" if os.name == "nt" else "config")
    for file in ("demo.gguf", "proj.gguf"):
        (root / "models" / file).write_bytes(b"test")
    profile = dict(id="demo", engine="sd", kind="checkpoint", name="Example", model="models/demo.gguf",
                   steps=5, cfg=4)
    (config / "pictures.json").write_text(json.dumps(dict(profiles=[profile], selected="demo")))
    parts = [dict(role="weight", size=4, path="demo.gguf"), dict(role="vision", size=4, path="proj.gguf")]
    model = dict(id="eye", alias="vision", family="Example", files=parts)
    (config / "models.json").write_text(json.dumps(dict(models=[model, dict(model, id="text", alias="plain",
                                                                          files=parts[:1])])))
    try:
        assert call("image", "list")["items"][0]["selected"]
        call("image", "generate", "test", "--model", "missing", code=4)
        call("image", "generate", "test", "--size", "3x3", code=2)
        out = str(root / "result.png")
        row = call("image", "generate", "test", "--model", "Example", "--size", "256x256",
                   "--output", out, "--seed", "42")
        assert row["seed"] == 42 and row["state"] == "completed"
        png = Path(out).read_bytes()
        assert png.startswith(b"\x89PNG") and Path(row["path"]).read_bytes() == png
        call("image", "generate", "test", "--output", out, code=2)
        call("image", "generate", "fail", code=1)
        first = call("image", "generate", "slow", "-d")["id"]
        second = call("image", "generate", "queued", "-d")["id"]
        third = call("image", "generate", "edit", "--init", out, "--strength", "0.5", "-d")["id"]
        Path(out).unlink()
        call("image", "promote", third)
        assert [item["id"] for item in call("image", "jobs")["items"]] == [first, third, second]
        call("image", "cancel", second)
        assert call("image", "status", second)["state"] == "cancelled"
        call("daemon", "stop", code=3)
        for _ in range(40):
            if not call("image", "jobs")["items"]:
                break
            time.sleep(.2)
        assert call("image", "status", third)["state"] == "completed"
        assert not call("image", "release")["loaded"]
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            port = str(sock.getsockname()[1])
        assert call("image", "start", "--port", port)["listening"]
        call("daemon", "stop", code=3)
        api = http.client.HTTPConnection("127.0.0.1", int(port), timeout=6)
        api.request("POST", "/v1/images/generations", json.dumps(dict(prompt="sample", size="256x256")),
                    {"Content-Type": "application/json"})
        response = api.getresponse()
        body = response.read()
        assert response.status == 200 and json.loads(body)["data"][0]["b64_json"], (response.status, body[:100])
        api.close()
        assert not call("image", "stop")["listening"]
        with sqlite3.connect(root / "data/studio.db") as db:
            records = db.execute("SELECT payload FROM picture_records WHERE kind='image'").fetchall()
            assert len(records) == 4 and all("init" not in json.loads(item[0]) for item in records)
        db.close()
        call("daemon", "stop")
        assert call("image", "status", third)["state"] == "completed"
        assert not call("daemon", "status")["running"]
        print("image queue OK", flush=True)
        Path(out).write_bytes(png + bytes(130000))
        call("ocr", out, code=4)
        call("ocr", out, "--model", "text", code=4)
        assert call("ocr", out, "--model", "eye")["text"] == "# Page"
        instance = call("ps")["items"][0]["id"]
        doc = str(root / "page.md")
        assert call("ocr", out, "--output", doc)["pages"] == 1
        assert Path(doc).read_bytes() == b"# Page\n"
        call("ocr", out, "--output", doc, code=2)
        if b"--page" in subprocess.check_output([str(exe), "ocr", "--help"], env=env):
            pdf = root / "pages.pdf"
            pdf.write_bytes(blank_pdf())
            call("ocr", str(pdf), "--page", "3", code=2)
            assert call("ocr", str(pdf), "--page", "2")["pages"] == 1
            assert call("ocr", str(pdf))["text"] == "# Page\n\n# Page"
            print("PDF OK", flush=True)
        other = "8K" if call("ps")["items"][0]["context"] != 8192 else "16K"
        call("serve", "eye", "--ctx", other, "-d")
        for _ in range(40):
            if len([row for row in call("ps")["items"] if row["state"] == "ready"]) == 2:
                break
            time.sleep(.2)
        call("ocr", out, code=3)
        assert call("ocr", out, "--instance", instance)["text"] == "# Page"
        assert call("chat", "list")["items"] == []
        print("OCR OK", flush=True)
    finally:
        for args in (("image", "stop"), ("stop", "--all")):
            subprocess.run([str(exe), *args], input=b"", capture_output=True, env=env, timeout=12)
        # Stop is asynchronous. Windows console workers may take the full
        # five-second grace period before modelisled can close SQLite.
        deadline = time.monotonic() + 10
        while call("daemon", "status")["running"] and call("ps")["items"]:
            if time.monotonic() >= deadline:
                raise AssertionError("Media test workers did not exit")
            time.sleep(.15)
        call("daemon", "stop")
        assert not call("daemon", "status")["running"]

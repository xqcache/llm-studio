"""Offline DFlash2 discovery, exact selection and per-engine update checks."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def cli(*args, code=0):
    p = subprocess.run([sys.argv[1], *args, "--json", "--offline"], env=env,
                       capture_output=True, encoding="utf-8", timeout=12)
    assert p.returncode == code, (args, p.returncode, p.stderr, p.stdout)
    return json.loads(p.stderr if code else p.stdout)


def cache(suffix, data):
    url = "https://hf-mirror.com/api/models" + suffix
    key = hashlib.sha256(url.encode()).hexdigest()
    (root / "cache/metadata" / f"cli-{key}.json").write_text(json.dumps(data))


def blob(file):
    return dict(rfilename=file, size=13, lfs=dict(sha256="b"*64))


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    env = dict(os.environ, MODELISLE_HOME=tmp, LLM_STUDIO_HOME=tmp)
    for name in ("config", "run", "models", "cache/metadata"):
        (root / name).mkdir(parents=True)
    repo = "vendor/Example-8B-assistant"
    target = dict(id="one", family="Example-8B", repo="org/Example-8B-GGUF", quant="Q4_K_M")
    other = dict(target, id="two")
    config = root / ("config/windows" if os.name == "nt" else "config")
    config.mkdir(exist_ok=True)
    catalog = config / "models.json"
    catalog.write_text(json.dumps(dict(models=[other, target])))
    before = catalog.read_bytes()
    file = "dflash2-Example-8B-Q4_0.gguf"
    source = dict(id=repo, sha="a"*40, siblings=[
        blob(file), blob("more/"+file), blob("dflash2-Q8_0.gguf"),
        blob("mmproj-Q8_0.gguf"), blob("main.gguf"), dict(rfilename="dflash2-Q3.gguf", size=42)])
    mixed = dict(id=target["repo"], sha="c"*40, siblings=[blob("main.gguf"), blob(file)])
    wrong = dict(id="org/Example-30B-DFlash2", sha="d"*40, siblings=[blob("Q8_0.gguf")])
    legacy = dict(id="org/Example-8B-DFlash", sha="e"*40, siblings=[blob("Q8_0.gguf")])
    for card in (source, mixed, wrong, legacy):
        cache("/"+card["id"]+"?blobs=true", card)
    cache("?search=Example-8B&full=true&cardData=true&limit=100", [source, mixed, wrong, legacy])
    search = ("draft", "search", "one", "--engine", "llama")
    rows = cli(*search)["items"]
    assert len(rows) == 4 and {r["repo"] for r in rows} == {repo, mixed["id"]}, rows
    assert len(cli(*search, "--query", "https://huggingface.co/"+repo)["items"]) == 3
    assert len(cli(*search, "--query", "assistant")["items"]) == 3
    assert not cli(*search, "--query", wrong["id"])["items"]
    packed = dict(id="example/Example-8B-INT4-assistant", sha="9"*40,
                  config=dict(architectures=["DFlash2DraftModel"], quantization_config=dict(format="packed")),
                  siblings=[blob("model.safetensors"), dict(rfilename="config.json", size=12, blobId="6"*40)])
    cache("/"+packed["id"]+"?blobs=true", packed)
    mismatch = cli(*search, "--query", packed["id"])
    assert not mismatch["items"] and mismatch["otherFormats"] == ["Safetensors"]
    if sys.platform == "darwin":
        hit = cli("draft", "search", "one", "--engine", "splash", "--query", packed["id"])["items"]
        assert len(hit) == 1 and hit[0]["compatibility"] == "unknown"
    cli(*search, "--query", "https://invalid.test/"+repo, code=2)
    cli("draft", "search", "one", "--engine", "unknown", code=2)
    link = ("draft", "link", "one", "--engine", "llama", "--repo", repo, "--dry-run")
    cli(*link, code=3)
    cli(*link, "--quant", "Q4_0", code=3)
    cli(*link, "--file", "main.gguf", code=4)
    plan = cli(*link, "--file", file, "--direct")
    assert plan["id"] == "one" and plan["file"] == file and plan["revision"] == source["sha"]
    assert plan["downloadBytes"] == 13 and plan["route"] == "direct"
    assert catalog.read_bytes() == before and not list((root / "models").iterdir())
    folder = "_shared/DFlash2/pkg-test"
    pkg = root / "models" / folder
    pkg.mkdir(parents=True)
    stub = b"tiny fixture!"
    (pkg / "draft.gguf").write_bytes(stub)
    sha = hashlib.sha256(stub).hexdigest()
    source["siblings"][0]["lfs"]["sha256"] = sha
    cache("/"+repo+"?blobs=true", source)
    manifest = dict(repo=repo, engine="llama", folder=folder, revision=source["sha"], sourceFile=file,
                    files=[dict(path=folder+"/draft.gguf", size=len(stub), sha256=sha)])
    (pkg / "studio-draft.json").write_text(json.dumps(manifest))
    other["draftBindings"] = dict(llama=folder)
    catalog.write_text(json.dumps(dict(models=[other, target])))
    local = cli(*link, "--file", file)
    assert local["status"] == "installed" and local["downloadBytes"] == 0, local
    target["draftBindings"] = dict(llama=folder)
    target["draft"] = "_shared/DFlash2/legacy"
    catalog.write_text(json.dumps(dict(models=[other, target])))
    before = catalog.read_bytes()
    assert cli(*link, "--file", file)["status"] == "linked"
    update = ("update", "one", "--draft", "--dry-run")
    cli(*update, code=3)
    source["sha"] = "c"*40
    cache("/"+repo+"?blobs=true", source)
    assert not cli(*update, "--engine", "llama")["available"]
    source["siblings"][0]["lfs"]["sha256"] = "f"*64
    cache("/"+repo+"?blobs=true", source)
    assert cli(*link, "--file", file)["status"] == "update"
    assert cli(*update, "--engine", "llama")["available"]
    checks = cli("check", "--all", "--draft", "--engine", "llama")["items"]
    assert len(checks) == 1 and checks[0]["status"] == "update", checks
    assert checks[0]["linkedModels"] == ["two", "one"]
    assert catalog.read_bytes() == before and (pkg / "draft.gguf").read_bytes() == stub

    if os.name == "posix":
        import pty
        import select
        import fcntl
        import termios
        import struct
        import time

        (config / "settings.json").write_text(json.dumps(dict(language="en-US", defaultEngine="llama")))
        env.update(TERM="xterm-256color", HF_HUB_OFFLINE="1")
        master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 90, 0, 0))
        proc = subprocess.Popen([sys.argv[1], "tui"], env=env, stdin=slave, stdout=slave, stderr=slave)

        def expect(text, keys=b""):
            if keys:
                os.write(master, keys)
            data = b""
            deadline = time.monotonic() + 5
            while text.encode() not in data:
                assert time.monotonic() < deadline, (text, data[-800:])
                if select.select([master], [], [], .1)[0]:
                    data += os.read(master, 16384)

        try:
            expect("ID  two")
            expect(repo, b"d")
            expect("Enter Search", b"/")
            expect("Q8_0", repo.encode()+b"\r")
            expect("Q8_0", b"r")
            expect("Enter Confirm", b"\r")
            expect("No change", b"\x1b")
            expect("Local models", b"\x1b")
            os.write(master, b"q")
            assert proc.wait(timeout=5) == 0
            assert catalog.read_bytes() == before
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
            os.close(master)
            os.close(slave)

"""Black box checks use an isolated workspace, no network or installed models."""
import hashlib
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile
import unicodedata

exe = Path(sys.argv[1]).resolve()


def cli(*args, code=0):
    p = subprocess.run([str(exe), *args, "--json"], env=env, capture_output=True,
                       timeout=10, encoding="utf-8")
    assert p.returncode == code, (args, p.returncode, p.stderr, p.stdout)
    assert not (p.stdout if code else p.stderr), p
    return json.loads(p.stderr if code else p.stdout)


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp) / "isolated 工作区"
    env = dict(os.environ, LLM_STUDIO_HOME=str(root))
    env.pop("DISPLAY", None)
    env.pop("MODELISLE_HOME", None)
    assert exe.stem == "modelisle"
    assert cli("version") == cli("--version")
    assert cli("bad-command", code=2)["code"] == 2
    env["LLM_STUDIO_HOME"] = "relative-root"
    cli("doctor", code=1)
    assert "modelisle run" in cli("run", "--help")["help"]
    env["LLM_STUDIO_HOME"] = str(exe)
    cli("doctor", code=1)
    env["LLM_STUDIO_HOME"] = str(root)
    report = cli("doctor")
    assert not report["ready"] and report["homeSource"] == "LLM_STUDIO_HOME"
    assert Path(report["home"]) == root
    for name in ("models", "engines", "runtimes"):
        assert Path(report[name]) == root / name
    assert not root.exists()
    legacy = Path(tmp) / "unused"
    env.update(MODELISLE_HOME=str(root), LLM_STUDIO_HOME=str(legacy))
    assert cli("doctor")["homeSource"] == "MODELISLE_HOME"
    assert Path(cli("config", "get", "home")["value"]) == root
    assert cli("doctor", "--fix")["ready"]
    assert not legacy.exists()
    assert all((root / name).is_dir() for name in ("models", "engines", "runtimes", "cache", "data"))
    assert cli("list")["items"] == []
    cli("engine", "check", "unsupported", code=4)
    cli("run", "not-installed", "--offline", "hello", code=4)
    cli("run", "model", "--direct", "--proxy", code=2)
    for invalid in ("http://host", "http://user:token@host:8080", "https://invalid:8888", "socks5://localhost:0"):
        assert "token" not in cli("engine", "check", "llama", "--proxy", invalid, code=2)["error"]
    tools = cli("engine", "list")["items"]
    assert "llama" in {t["id"] for t in tools}
    if sys.platform.startswith("linux"):
        assert "splash" not in {t["id"] for t in tools}
    config = root / ("config/windows" if os.name == "nt" else "config")
    settings = config / "settings.json"
    settings.write_text('{"privateToken":"never-print","other":42}')
    assert "privateToken" not in cli("config", "list")
    assert cli("config", "get", "models.proxy")["value"] is True
    assert cli("config", "set", "models.proxy", "false")["value"] is False
    assert json.loads(settings.read_text())["other"] == 42
    assert not cli("config", "get", "models.proxy")["value"]
    for lang, title in (("zh-CN", "用法"), ("en-US", "Usage")):
        cli("config", "set", "language", lang)
        main = cli("--help")["help"]
        assert main.startswith(title) and main == cli("-h")["help"] == cli()["help"]
        assert "  rm " in main and "--tool-proxy" not in main
        assert cli("engine", "install", "--help") == cli("help", "engine", "install")
        assert "--proxy" in cli("engine", "install", "-h")["help"]
        assert "--tool-proxy" in cli("run", "--help")["help"]
        assert "--dry-run" in cli("rm", "demo", "--yes", "--help")["help"]
        assert "  model " not in main
        assert cli("update", "-h") == cli("help", "update")
        assert "--direct" in cli("check", "--help")["help"]
        assert "--draft" in cli("check", "--help")["help"]
        for cmd in (["check"], ["engine", "check"]):
            assert "--all" in cli(*cmd, "--help")["help"]
        assert "--dry-run" in cli("update", "--help")["help"]
        assert "--draft" in cli("update", "--help")["help"]
        for topic in ("check", "update", "alias set", "", "run", "serve", "engine", "engine check", "engine install", "rm", "pull",
                      "doctor", "daemon", "config", "gateway", "chat", "download"):
            for line in cli(*topic.split(), "--help")["help"].splitlines():
                assert sum(2 if unicodedata.east_asian_width(c) in ("W", "F") else 1
                           for c in line) <= 80, line
    for group in ("gateway", "alias", "chat", "config", "daemon", "engine", "download"):
        assert cli(group) == cli(group, "-h")
    for topic, missing in (("config set", ["language"]), ("alias set", ["a"]),
                           ("gateway start", ["--port"]), ("run", ["--alias"]),
                           ("check", []), ("update", ["--alias"]), ("check", ["--draft"]),
                           ("rm", []), ("engine install", []), ("chat show", [])):
        args = topic.split()
        assert cli(*args, *missing, code=2)["help"] == cli(*args, "--help")["help"]
    cli("model", "list", code=2)
    assert cli("check", "--all", "--offline")["items"] == []
    assert cli("engine", "check", "--all")["items"] == []
    for invalid in ("check --all a --offline", "check --all --alias a --offline", "update --all --offline",
                    "engine check --all llama", "engine update --all"):
        cli(*invalid.split(), code=2)
    cli("help", "missing", code=2)
    cli("engine", "missing", "--help", code=2)
    assert not (root / "run/llmsd.lock").exists()
    def plain(*args, columns=100):
        return subprocess.run([str(exe), *args], env=dict(env, COLUMNS=str(columns)),
                              check=True, capture_output=True, timeout=10,
                              encoding="utf-8").stdout.splitlines()

    # Search with an offline fixture, including an unknown scale and long repo.
    url = "https://hf-mirror.com/api/models?search=demo&filter=gguf&limit=100"
    cache = root / "cache/metadata" / ("cli-" + hashlib.sha256(url.encode()).hexdigest() + ".json")
    cache.parent.mkdir(parents=True, exist_ok=True)
    repos = [("org/Example-35B-A3B-Long-Edition-GGUF", "35B", 12345678),
             ("lab/Model-9B", "9B", 57), ("other/demo", "", 0)]
    cache.write_text(json.dumps([{"id": r, "downloads": n} for r, _, n in repos]))
    search = ("search", "demo", "--offline")
    expected = [("repo", "size", "downloads")] + repos
    width = max(len(r) for r, _, _ in expected)
    assert plain(*search) == [f"{r:<{width}}  {s or '-':>4}  {n:>9}" for r, s, n in expected]
    assert cli(*search)["items"] == [{"repo": r, "size": s, "downloads": n} for r, s, n in repos]
    boxed = plain(*search, "--table")
    assert boxed == plain("--table", *search)
    rule = "+" + "-" * (width + 2) + "+------+-----------+"
    assert boxed[0] == boxed[2] == boxed[-1] == rule
    assert [boxed[1]] + boxed[3:-1] == [
        f"| {r:<{width}} | {s or '-':>4} | {n:>9} |" for r, s, n in expected]
    assert all(len(line) == 40 for line in plain(*search, "--table", columns=40))
    err = cli(*search, "--table", code=2)["error"]
    assert "--json" in err and "--table" in err
    assert "--table" in cli("search", "--help")["help"]
    narrow = plain(*search, columns=40)
    assert all(len(line) <= 40 for line in narrow)
    assert narrow[1][:23] + narrow[2] == repos[0][0]
    assert narrow[1].endswith("35B   12345678")

    index = config / "models.json"

    # Two models share a single draft. A revision-only change is not an update.
    folder = "_shared/DFlash2/pkg-test"
    package = root / "models" / folder
    package.mkdir(parents=True)
    (package / "config.json").write_bytes(b"{}")
    (package / "model.safetensors").write_bytes(b"test")
    sha = hashlib.sha256(b"test").hexdigest()
    files = [{"path": folder + "/config.json", "size": 2, "gitBlob": "a"*40},
             {"path": folder + "/model.safetensors", "size": 4, "sha256": sha}]
    manifest = dict(repo="fixture/draft", folder=folder, revision="1"*40, files=files)
    (package / "studio-draft.json").write_text(json.dumps(manifest))
    linked = [{"id": key, "draft": folder} for key in ("a", "b")]
    index.write_text(json.dumps({"models": linked}))
    url = "https://hf-mirror.com/api/models/fixture/draft?blobs=true"
    source = cache.parent / ("cli-" + hashlib.sha256(url.encode()).hexdigest() + ".json")
    blobs = [{"rfilename": "config.json", "size": 2, "blobId": "a"*40},
             {"rfilename": "model.safetensors", "lfs": {"size": 4, "sha256": sha}}]
    remote = dict(id="fixture/draft", sha="2"*40, siblings=blobs)
    source.write_text(json.dumps(remote))
    items = cli("check", "--all", "--draft", "--offline")["items"]
    assert len(items) == 1 and items[0]["linkedModels"] == ["a", "b"] and items[0]["status"] == "current", items
    assert not cli("update", "a", "--draft", "--offline", "--dry-run")["available"]
    cli("update", "--draft", "--offline", "--dry-run", code=2)
    cli("update", "a", "--draft", "--offline", "--yes", code=5)
    blobs[0]["blobId"] = "b"*40
    source.write_text(json.dumps(remote))
    cli("alias", "set", "a", "demo")
    draft = cli("check", "--draft", "--alias", "demo", "--offline")["items"][0]
    assert draft["changedFiles"] == ["config.json"] and draft["status"] == "update"
    preview = cli("update", "--alias", "demo", "--draft", "--direct", "--dry-run", "--offline")
    assert preview["kind"] == "draft" and preview["id"] == "a" and preview["bytes"] == 2
    assert preview["changedFiles"] == ["config.json"] and preview["route"] == "direct"
    assert preview["dryRun"] and preview["revision"] == remote["sha"] and not preview["reuse"]
    assert not (root / "run/llmsd.lock").exists()
    assert json.loads(index.read_text())["models"] == linked
    cli("alias", "reset", "a")
    blobs[1]["lfs"]["sha256"] = "c"*64
    source.write_text(json.dumps(remote))
    legacy_dir = package.parent / "legacy"
    legacy_dir.mkdir()
    (legacy_dir / "model.safetensors").write_bytes(b"test")
    items = cli("check", "--all", "--offline")["items"]
    assert len(items) == 4 and [m["status"] for m in items].count("unknown") == 3
    assert next(m for m in items if m["status"] == "update")["bytes"] == 6
    assert any("DFlash2" in line for line in plain("check", "--all", "--offline", "--table"))
    # A failed repository must not mask the rest of the results.
    index.write_text(json.dumps({"models": linked + [{"id": "c", "repo": "missing/fixture"}]}))
    result = subprocess.run([str(exe), "check", "--all", "--offline", "--json"], env=env,
                            capture_output=True, timeout=10, encoding="utf-8")
    assert result.returncode == 1 and not result.stderr, result
    assert {m["status"] for m in json.loads(result.stdout)["items"]} == {"unknown", "error", "update"}
    assert (package / "model.safetensors").read_bytes() == b"test"

    index.write_text(json.dumps({"models": [{"id": "a", "family": "中文模型", "quant": "Q8_0"},
                                           {"id": "b", "family": "Cafe\u0301\t", "quant": "Q4_K_M"}]}))
    assert cli("list")["items"][0]["author"] == ""
    header, wide, accent = plain("list")
    assert header.startswith("id  name      author  quant")
    assert wide.startswith("a   中文模型  -       Q8_0")
    assert "| a  | 中文模型 |" in plain("list", "--table")[3]
    assert plain("inspect", "a", "--table")[1].startswith("| field")
    assert accent.startswith("b   Cafe\u0301      -       Q4_K_M")
    index.write_text(json.dumps({"models": [{"id": "a", "repo": "org/test", "quant": "Q8_0"},
                                           {"id": "b", "repo": "org/test", "quant": "Q8_0"}]}))
    assert [row["author"] for row in cli("list")["items"]] == ["org", "org"]
    assert cli("inspect", "a")["author"] == "org"
    boxed = plain("list", "--table")
    author_column = [cell.strip() for cell in boxed[1].split("|")].index("author")
    assert boxed[3].split("|")[author_column].strip() == "org"
    assert cli("inspect", "a")["id"] == "a"
    cli("update", "a", "--draft", "--dry-run", "--offline", code=4)
    cli("inspect", "org/test", code=3)
    cli("inspect", "missing", code=4)
    cli("rm", "org/test", "--yes", code=3)
    cli("rm", "missing", code=4)
    cli("rm", "--yes", code=2)

    index.write_text(json.dumps({"models": [
        {"id": "a", "family": "Demo4-35B-A3B", "alias": "local/legacy", "quant": "Q8_0"},
        {"id": "b", "family": "Demo4-35B-A3B", "quant": "Q4_K_M"},
        {"id": "c", "repo": "org/Text-Reader-0-GGUF", "quant": "BF16"}]}))
    original = index.read_bytes()
    assert [m["cliAlias"] for m in cli("list")["items"]] == [
        "demo4:35b", "demo4:35b", "text-reader:bf16"]
    assert cli("inspect", "--alias=text-reader:bf16")["id"] == "c"
    assert cli("run", "--alias", "demo4:35b", "--quant", "Q4_K_M", "--dry-run")["model"] == "b"
    for action in ("run", "serve", "inspect", "rm"):
        cli(action, "--alias", "no-such-alias", code=4)
        cli(action, "--alias", "demo4:35b", code=3)
    cli("alias", "set", "a", "--invalid", code=2)
    assert cli("alias", "set", "a", "写作")["cliAlias"] == "写作"
    assert cli("inspect", "--alias", "写作")["alias"] == "local/legacy"
    assert cli("inspect", "local/legacy")["id"] == "a"
    assert cli("run", "写作", "--offline", "--dry-run")["model"] == "a"
    assert cli("alias", "set", "b", "写作")["cliAlias"] == "写作"
    cli("rm", "--alias", "写作", "--yes", code=3)
    assert cli("alias", "reset", "a")["cliAlias"] == "demo4:35b"
    assert cli("inspect", "--alias", "写作")["id"] == "b"
    cli("alias", "reset", "b")
    assert index.read_bytes() == original

    # Only synthetic files under the temporary workspace are registered.
    repo = root / "models/org/test"
    repo.mkdir(parents=True)
    for filename in ("a.gguf", "b.gguf", "shared.gguf"):
        (repo / filename).write_bytes(b"test")
    shared = {"path": "org/test/shared.gguf", "role": "vision", "size": 4}
    def record(key):
        weight = {"path": f"org/test/{key}.gguf", "role": "weight", "size": 4}
        return {"id": key, "alias": f"alias-{key}", "repo": "org/test", "files": [weight, shared]}

    # Old imports lack aggregate bytes. Count only weights, including every shard.
    shards = [{"role": "weight", "size": 4 * 2**30},
              {"role": "weight", "size": 2**29}, shared]
    index.write_text(json.dumps({"models": [
        {"id": "split", "files": shards},
        {"id": "stored", "bytes": 3 * 2**19},
        {"id": "stat", "files": [{"role": "weight", "path": "org/test/a.gguf"}]},
        {"id": "missing", "files": [shards[0], {"role": "weight", "path": "org/test/no.gguf"}]},
        {"id": "partial", "parts": 3, "files": shards},
    ]}))
    original = index.read_bytes()
    for flags in ((), ("--table",)):
        lines = plain("list", *flags)
        header = lines[1] if flags else lines[0]
        assert "size" in header and "bytes" not in header
        assert any("4.50 GiB" in line for line in lines)
        assert any("1.50 MiB" in line for line in lines)
    items = cli("list")["items"]
    assert [m.get("bytes") for m in items] == [9 * 2**29, 3 * 2**19, 4, None, None]
    assert all("size" not in m for m in items)
    assert cli("inspect", "split")["bytes"] == 9 * 2**29
    assert index.read_bytes() == original

    for bad in ("../a.gguf", "org/test/../a.gguf", "org/test/a.json", "org/test/dir.gguf"):
        (repo / "dir.gguf").mkdir(exist_ok=True)
        m = record("a")
        m["files"][0]["path"] = bad
        index.write_text(json.dumps({"models": [m]}))
        cli("rm", "a", "--yes", code=3)
    if os.name != "nt":
        link = repo / "link.gguf"
        link.symlink_to(repo / "a.gguf")
        m = record("a")
        m["files"][0]["path"] = "org/test/link.gguf"
        index.write_text(json.dumps({"models": [m]}))
        cli("rm", "a", "--yes", code=3)
        assert link.is_symlink()
    index.write_text(json.dumps({"models": [dict(record("a"), managedExternally=True)]}))
    cli("rm", "a", "--yes", code=3)
    index.write_text(json.dumps({"models": [record("a"), record("b")], "format": 1}))
    settings.write_text(json.dumps({"active": "a", "other": 42}))
    before = index.read_bytes()
    if os.name != "nt":
        # A numbered selection is separate from the final removal confirmation.
        import pty

        def select_alias(answer, *options, code=0):
            master, slave = pty.openpty()
            try:
                proc = subprocess.Popen([str(exe), "rm", "--alias", "test", *options],
                                        env=env, stdin=slave, stdout=subprocess.PIPE,
                                        stderr=subprocess.PIPE)
                os.write(master, answer)
                out, err = proc.communicate(timeout=8)
                assert proc.returncode == code and b"1) a" in err and b"2) b" in err, (out, err)
                return out, err
            finally:
                os.close(master)
                os.close(slave)

        out, _ = select_alias(b"2\n", "--dry-run")
        assert b"org/test/b.gguf" in out and b"org/test/a.gguf" not in out
        select_alias(b"\n", "--yes", code=5)
        select_alias(b"3\n", "--yes", code=2)
        _, err = select_alias(b"2\nn\n", code=5)
        assert b"[y/N]" in err and index.read_bytes() == before

    cli("alias", "set", "a", "demo")
    plan = cli("rm", "--alias", "demo", "--dry-run")
    assert plan["bytes"] == 4 and plan["files"] == ["org/test/a.gguf"]
    assert not plan["removed"] and plan["shared"] == ["org/test/shared.gguf"]
    cli("rm", "a", code=5)
    assert "help" in cli("rm", "a", "--yes", "--help")
    assert index.read_bytes() == before and (repo / "a.gguf").is_file()
    pending = config / "downloads.json"
    pending.write_text(json.dumps({"pending": [record("a")]}))
    cli("rm", "a", "--yes", code=3)
    assert index.read_bytes() == before and (repo / "a.gguf").is_file()
    pending.unlink()
    result = cli("remove", "a", "--yes")
    assert result["removed"] and not (repo / "a.gguf").exists()
    assert (repo / "b.gguf").read_bytes() == (repo / "shared.gguf").read_bytes() == b"test"
    assert json.loads(settings.read_text()) == {"active": "b", "other": 42}
    assert json.loads(index.read_text()) == {"models": [record("b")], "format": 1}
    cli("rm", "a", "--yes", code=4)
    if os.name != "nt":
        # Actually delete the second synthetic match; preserve the other one.
        (repo / "a.gguf").write_bytes(b"test")
        index.write_bytes(before)
        cli("alias", "reset", "a")
        select_alias(b"2\ny\n")
        assert (repo / "a.gguf").is_file() and not (repo / "b.gguf").exists()
        assert (repo / "shared.gguf").is_file()
        assert [m["id"] for m in cli("list")["items"]] == ["a"]

    # Scope includes older chats outside the 100 most recent results, across engines.
    database = root / "data/studio.db"
    assert cli("chat", "clear", "--dry-run")["count"] == 0 and not database.exists()
    database.touch()
    assert cli("chat", "list")["items"] == []
    with sqlite3.connect(database) as db:
        db.executemany("INSERT INTO chat_sessions VALUES(?,?,?,?,?)",
                       [(str(i), "engine" + str(i%2), "demo", i, "fixture") for i in range(105)])
        db.executemany("INSERT INTO chat_messages(session, role, content, image) VALUES(?,?,?,0)",
                       [(str(i), "user", "test") for i in range(105)])
        db.execute("INSERT INTO picture_records VALUES('fixture','keep','{}')")
        db.execute("INSERT INTO token_usage(engine,hour,input) VALUES('fixture','test',7)")
    db.close()
    assert len(cli("chat", "list")["items"]) == 100
    cli("chat", "rm", "missing", "--yes", code=4)
    cli("chat", "rm", "--yes", code=2)
    cli("chat", "clear", "extra", "--yes", code=2)
    cli("chat", "rm", "1", code=5)
    cli("chat", "clear", code=5)
    assert cli("chat", "rm", "1", "--dry-run", "--yes")["removed"] == 0
    assert cli("chat", "rm", "1", "--yes")["removed"] == 1
    cli("chat", "show", "1", code=4)
    assert cli("chat", "show", "10")["items"]
    assert cli("chat", "clear", "--dry-run")["count"] == 104
    if os.name != "nt":
        import select
        for answer, expected in [(b"\n", 5), (b"y\n", 3), (b"y\n", 0)]:
            master, slave = pty.openpty()
            proc = subprocess.Popen([str(exe), "chat", "clear"], env=env, stdin=slave,
                                    stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            try:
                prompt = b""
                while b"[y/N]" not in prompt:
                    assert select.select([proc.stderr], [], [], 8)[0], prompt
                    part = os.read(proc.stderr.fileno(), 4096)
                    assert part, prompt
                    prompt += part
                assert b"104" in prompt
                if expected == 3:
                    with sqlite3.connect(database) as db:
                        db.execute("UPDATE chat_sessions SET updated=200 WHERE id='2'")
                    db.close()
                os.write(master, answer)
                out, err = proc.communicate(timeout=8)
                assert proc.returncode == expected, (out, err)
                if expected:
                    assert cli("chat", "clear", "--dry-run")["count"] == 104
            finally:
                os.close(master)
                os.close(slave)
                if proc.poll() is None:
                    proc.kill()
                    proc.wait()
    else:
        assert cli("chat", "clear", "--yes")["removed"] == 104
    assert not cli("chat", "list")["items"]
    with sqlite3.connect(database) as db:
        assert db.execute("SELECT count(*) FROM chat_messages").fetchone() == (0,)
        assert db.execute("SELECT id FROM picture_records").fetchone() == ("keep",)
        assert db.execute("SELECT input FROM token_usage").fetchone() == (7,)
    db.close()

    settings.write_text("{")
    cli("config", "set", "models.proxy", "true", code=1)
    assert settings.read_text() == "{"

"""Black box checks use an isolated workspace, no network or installed models."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()


def cli(*args, code=0, binary=exe):
    p = subprocess.run([str(binary), *args, "--json"], env=env, capture_output=True,
                       timeout=10, encoding="utf-8")
    assert p.returncode == code, (args, p.returncode, p.stderr, p.stdout)
    assert not (p.stdout if code else p.stderr), p
    return json.loads(p.stderr if code else p.stdout)


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp) / "isolated 工作区"
    env = dict(os.environ, LLM_STUDIO_HOME=str(root))
    env.pop("DISPLAY", None)
    env.pop("MODELISLE_HOME", None)
    assert cli("version") == cli("--version", binary=exe.with_name("llm-studio" + exe.suffix))
    assert cli("version") == cli("--version", binary=exe.with_name("modelisle" + exe.suffix))
    assert cli("bad-command", code=2)["code"] == 2
    env["LLM_STUDIO_HOME"] = "relative-root"
    cli("doctor", code=1)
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
    index = config / "models.json"
    index.write_text(json.dumps({"models": [{"id": "a", "repo": "org/test", "quant": "Q8_0"},
                                           {"id": "b", "repo": "org/test", "quant": "Q8_0"}]}))
    assert len(cli("list")["items"]) == 2
    assert cli("inspect", "a")["id"] == "a"
    cli("inspect", "org/test", code=3)
    cli("inspect", "missing", code=4)
    settings.write_text("{")
    cli("config", "set", "models.proxy", "true", code=1)
    assert settings.read_text() == "{"

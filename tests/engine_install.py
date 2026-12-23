"""Offline installation, rejection and rollback of a local synthetic engine."""
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile

script = (Path(__file__).resolve().parents[1] / "scripts/update-tool.py").read_text(encoding="utf-8")
with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    (root / "run").mkdir()
    archive = root / "fixture.tar.gz"
    engine = root / "engines/llama.cpp"

    def update(version, valid=True):
        if version != "rollback":
            with tarfile.open(archive, "w:gz") as out:
                data = b'#!/bin/sh\ntest "$1" = "--version"\n'
                info = tarfile.TarInfo("fixture/llama-server")
                info.size, info.mode = len(data), 0o755
                out.addfile(info, io.BytesIO(data))
        digest = hashlib.sha256(archive.read_bytes()).hexdigest() if valid else "0" * 64
        proc = subprocess.run([sys.executable, "-IB", "-c", script, "llama", str(archive), version, digest],
                              capture_output=True, cwd=root, timeout=10)
        assert (proc.returncode == 0) == valid, proc.stderr
        return json.loads((engine / "release.json").read_text())["version"]

    assert update("b1") == "b1"
    assert update("b2", valid=False) == "b1"
    assert update("b2") == "b2"
    assert update("rollback") == "b1"
    assert update("rollback") == "b2"

    if len(sys.argv) > 1:
        # Exercise real CLI result formatting without checking an external release.
        env = dict(os.environ, MODELISLE_HOME=str(root), LLM_STUDIO_HOME=str(root))
        cmd = [sys.argv[1], "engine", "rollback", "llama", "--yes"]
        result = subprocess.run(cmd, capture_output=True, env=env, timeout=15, text=True, check=True)
        assert "b2 → b1" in result.stdout and str(engine) in result.stdout, result
        assert result.stderr and "100%" not in result.stderr, result
        result = subprocess.run(cmd + ["--json"], capture_output=True, env=env, timeout=15, text=True, check=True)
        status = json.loads(result.stdout)
        assert status["current"] == "b2" and status["directory"] == str(engine), result
        assert not result.stderr, result

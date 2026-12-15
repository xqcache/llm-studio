"""Install an approved CLI archive while the managed service is stopped."""
import ctypes
import fcntl
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

BASE = Path(__file__).resolve().parent.parent


def exchange(a, b):
    # APFS swaps the two directories atomically, including on power loss.
    libc = ctypes.CDLL(None, use_errno=True)
    if libc.renamex_np(os.fsencode(a), os.fsencode(b), 0x00000002):
        raise OSError(ctypes.get_errno(), "无法交换版本目录")


def update(name, archive, version, expected):
    if name != "splash":
        raise ValueError("未知引擎")
    program = BASE / name
    backup = BASE / "run/backups" / name
    backup.parent.mkdir(exist_ok=True)
    with (BASE / "run/splash.lock").open("a+b") as lock, tempfile.TemporaryDirectory(dir=BASE) as scratch:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if (BASE / "run/splash.pid").exists():
            raise RuntimeError("请先停止服务")
        src = backup
        if version != "rollback":
            with open(archive, "rb") as f:
                if hashlib.file_digest(f, "sha256").hexdigest() != expected:
                    raise ValueError("安装包 SHA-256 不匹配")
            with tarfile.open(archive, "r:gz") as tf:
                tf.extractall(scratch, filter="data")
            candidates = list(Path(scratch).glob("*/release.json")) + list(Path(scratch).glob("release.json"))
            if len(candidates) != 1:
                raise ValueError("安装包布局不匹配")
            src = candidates[0].parent
        if not src.is_dir() or src.is_symlink() or program.is_symlink():
            raise ValueError("目录不合法或缺少备份")
        release = json.loads((src / "release.json").read_text())
        if version != "rollback" and release["version"] != version:
            raise ValueError("版本标记不匹配")
        for rel in ("engine/splash", "python/bin/python3", "install/launcher.py", "server/server.py"):
            if not (src / rel).is_file() or not (src / rel).resolve().is_relative_to(src.resolve()):
                raise ValueError("缺少工具文件 " + rel)
        for file in ("splash-control.py", "start.sh", "stop.sh", "splash"):
            dest=src/file
            if dest.is_symlink():
                raise ValueError("意外的软链接")
            if (program/file).exists():
                shutil.copy2(program/file, dest)
        # Validate from a sibling of splash, preserving the controller's relative root.
        stage = BASE / (".candidate-" + Path(scratch).name)
        src.rename(stage)
        try:
            args = [stage/"python/bin/python3", "-B", "-s", stage/"splash-control.py"]
            if json.loads((BASE/"config/settings.json").read_text())["active"]:
                args += ["check"]
            else:
                args = [args[0], "-B", "-s", stage/"install/launcher.py", "serve", "--help"]
            subprocess.run(args, check=True, timeout=45, stdout=subprocess.DEVNULL)
            exchange(program, stage)
        except BaseException:
            stage.rename(src)
            raise
        if backup.exists():
            exchange(stage, backup)
            shutil.rmtree(stage)
        else:
            stage.rename(backup)


if __name__ == "__main__":
    os.umask(0o077)
    update(*sys.argv[1:])

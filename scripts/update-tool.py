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
import time
from pathlib import Path

BASE = Path(__file__).resolve().parent.parent if "__file__" in globals() else Path.cwd()


def exchange(a, b):
    # APFS swaps the two directories atomically, including on power loss.
    libc = ctypes.CDLL(None, use_errno=True)
    if sys.platform.startswith("linux"):
        # Exchange within a filesystem using AT_FDCWD and RENAME_EXCHANGE.
        result = libc.renameat2(-100, os.fsencode(a), -100, os.fsencode(b), 2)
    else:
        result = libc.renamex_np(os.fsencode(a), os.fsencode(b), 0x00000002)
    if result:
        raise OSError(ctypes.get_errno(), "无法交换版本目录")


def update(name, archive, version, expected):
    if name not in ("splash", "llama"):
        raise ValueError("未知引擎")
    engines = BASE / "engines"
    if engines.is_symlink():
        raise ValueError("拒绝修改链接目录")
    engines.mkdir(exist_ok=True)
    program = engines / ("llama.cpp" if name == "llama" else name)
    backup = BASE / "run/backups" / name
    backup.parent.mkdir(exist_ok=True)
    lock_file = "llama.lock" if sys.platform.startswith("linux") else "splash.lock"
    with (BASE / "run" / lock_file).open("a+b") as lock, tempfile.TemporaryDirectory(dir=BASE) as scratch:
        # Downloads run independently. Serialize the short-lived installer transactions.
        deadline = time.monotonic() + 120
        while True:
            try:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except BlockingIOError:
                if time.monotonic() >= deadline:
                    raise RuntimeError("等待其他安装任务完成超时")
                time.sleep(0.2)
        if program.is_symlink() or backup.is_symlink():
            raise ValueError("拒绝修改链接目录")
        if program.exists() and (not (program / "release.json").is_file()
                or (name == "llama" and json.loads((program / "release.json").read_text()).get("tool") != name)
                or (name == "splash" and not (program / "splash-control.py").is_file())):
            raise ValueError("保留手动安装目录")
        if (BASE / "run" / (name + ".pid")).exists():
            raise RuntimeError("请先停止服务")
        src = backup
        if version != "rollback":
            with open(archive, "rb") as f:
                digest = hashlib.sha256()
                for block in iter(lambda: f.read(1024 * 1024), b""):
                    digest.update(block)
                if digest.hexdigest() != expected:
                    raise ValueError("安装包 SHA-256 不匹配")
            with tarfile.open(archive, "r:gz") as tf:
                tf.extractall(scratch, filter="data")
            if name == "llama":
                binaries = list(Path(scratch).rglob("llama-server"))
                if len(binaries) != 1 or binaries[0].is_symlink():
                    raise ValueError("缺少唯一的 llama-server")
                marker = binaries[0].parent / "release.json"
                with marker.open("x") as out:
                    json.dump({"version": version, "tool": name}, out)
            candidates = list(Path(scratch).glob("*/release.json")) + list(Path(scratch).glob("release.json"))
            if len(candidates) != 1:
                raise ValueError("安装包布局不匹配")
            src = candidates[0].parent
        if not src.is_dir() or src.is_symlink() or program.is_symlink():
            raise ValueError("目录不合法或缺少备份")
        release = json.loads((src / "release.json").read_text())
        if version != "rollback" and release["version"] != version:
            raise ValueError("版本标记不匹配")
        if name == "llama" and release.get("tool") != name:
            raise ValueError("不是受管的 llama.cpp 安装包")
        required = ("llama-server",) if name == "llama" else (
            "engine/splash", "python/bin/python3", "install/launcher.py", "server/server.py")
        for rel in required:
            if not (src / rel).is_file() or not (src / rel).resolve().is_relative_to(src.resolve()):
                raise ValueError("缺少工具文件 " + rel)
        for file in (() if name == "llama" else ("splash-control.py", "start.sh", "stop.sh", "splash")):
            dest=src/file
            if dest.is_symlink():
                raise ValueError("意外的软链接")
            if file != "splash-control.py" and (program/file).exists():
                shutil.copy2(program/file, dest)
        if name == "splash":
            controller = sys.stdin.read()
            if not controller:
                raise ValueError("缺少 Splash 控制脚本")
            (src / "splash-control.py").write_text(controller)
        # Validate from a sibling of splash, preserving the controller's relative root.
        stage = engines / (".candidate-" + Path(scratch).name)
        src.rename(stage)
        try:
            args = [stage/"python/bin/python3", "-B", "-s", stage/"splash-control.py"]
            if name == "llama":
                args = [stage / "llama-server", "--version"]
            elif (BASE/"config/settings.json").is_file() and json.loads((BASE/"config/settings.json").read_text()).get("active"):
                args += ["check"]
            else:
                args = [args[0], "-B", "-s", stage/"install/launcher.py", "serve", "--help"]
            subprocess.run(args, check=True, timeout=45, stdout=subprocess.DEVNULL)
            if not program.exists():
                stage.rename(program)
                return
            exchange(program, stage)
        except BaseException:
            stage.rename(src)
            raise
        try:
            if backup.exists():
                exchange(stage, backup)
            else:
                stage.rename(backup)
        except BaseException:
            exchange(program, stage)
            raise
        if stage.exists():
            shutil.rmtree(stage, ignore_errors=True)


if __name__ == "__main__":
    os.umask(0o077)
    update(*sys.argv[1:])

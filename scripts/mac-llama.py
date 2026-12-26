"""Invoked from the signed Qt resource with cwd set to MODELISLE_HOME."""
import ctypes
import errno
import fcntl
import json
import os
from pathlib import Path
import signal
import socket
import struct
import subprocess
import sys
import time
import tempfile

ROOT = Path.cwd()
SERVER = ROOT / "engines/llama.cpp/llama-server"
RECORD = ROOT / "run/llama.pid"


def identity(pid):
    proc = ctypes.CDLL("/usr/lib/libproc.dylib")
    info = ctypes.create_string_buffer(136)
    executable = ctypes.create_string_buffer(4096)
    if pid <= 1 or proc.proc_pidinfo(pid, 3, 0, info, len(info)) != len(info):
        return None
    if not proc.proc_pidpath(pid, executable, len(executable)):
        return None
    if Path(os.fsdecode(executable.value)).resolve() != SERVER.resolve():
        return None
    uid = struct.unpack_from("=I", info.raw, 20)[0]
    if uid != os.getuid():
        return None
    return [uid, *struct.unpack_from("=QQ", info.raw, 120)]


def command(model, cfg, root):
    weights, projector = [], None
    for entry in model["files"]:
        role = entry["role"]
        if role != "weight" and not (role == "vision" and cfg["vision"]):
            continue
        file = (root / entry["path"]).resolve()
        if not file.is_relative_to(root) or not file.is_file() or file.stat().st_size != entry["size"]:
            raise ValueError("模型文件不完整")
        if role == "weight":
            weights.append(file)
        else:
            projector = file
    if not weights or (cfg["vision"] and not projector):
        raise ValueError("缺少模型权重或视觉投影文件")
    args = [str(SERVER), "--model", str(sorted(weights)[0]), "--alias", cfg["modelId"],
            "--host", "127.0.0.1", "--port", str(cfg["port"]), "--parallel", "1", "--metrics",
            "--ctx-size", str(int(cfg["maxContext"][:-1]) * 1024), "--gpu-layers", cfg["gpuLayers"],
            "--flash-attn", cfg["flash"], "--batch-size", cfg["batch"],
            "--cache-type-k", cfg["kvType"], "--cache-type-v", cfg["kvType"]]
    folder = model.get("draftBindings", {}).get("llama")
    if folder:
        rel = Path(folder)
        draft = (root / rel / "draft.gguf").resolve()
        if (len(rel.parts) != 3 or rel.parts[:2] != ("_shared", "DFlash2")
                or not draft.is_relative_to(root) or draft != root / rel / "draft.gguf"
                or not draft.is_file() or not draft.stat().st_size):
            raise ValueError("DFlash2 GGUF 文件缺失或路径无效")
        manifest = draft.with_name("studio-draft.json")
        if manifest.is_symlink() or not manifest.is_file() or manifest.stat().st_size > 1024 * 1024:
            raise ValueError("DFlash2 GGUF 文件缺失或路径无效")
        info = json.loads(manifest.read_text())
        files = info.get("files", [])
        if (info.get("folder") != folder or info.get("engine") != "llama" or len(files) != 1
                or files[0].get("path") != folder + "/draft.gguf" or files[0].get("size") != draft.stat().st_size):
            raise ValueError("DFlash2 GGUF 文件缺失或路径无效")
        args.extend(["-md", str(draft), "--spec-type", "draft-dflash2"])
    if model.get("family") == "Xiaomi-OCR-0":
        if not projector:
            raise ValueError("小米 OCR 需要开启图片输入")
        args.extend(["--image-min-tokens", "1024"])
    if cfg["threads"] != "auto":
        args.extend(["--threads", cfg["threads"]])
    return args + (["--mmproj", str(projector)] if projector else ["--no-mmproj"])


def check_port(port):
    # Match the server's reuse policy after a stop. Never share a live listener.
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as check:
        check.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            check.bind(("127.0.0.1", port))
            check.listen(1)
        except OSError as exc:
            if exc.errno == errno.EADDRINUSE:
                raise RuntimeError(f"本机端口 {port} 已被占用，请稍后重试，或在「启动参数」中更换端口。") from exc
            raise RuntimeError(f"无法使用本机端口 {port}：{exc.strerror}") from exc


def run(action):
    if RECORD.exists():
        old = json.loads(RECORD.read_text())
        pid = old["pid"]
        if identity(pid) != old["identity"] or not old["identity"]:
            raise RuntimeError("无法核实进程身份，未执行操作")
        if action != "stop":
            raise RuntimeError("llama.cpp 已运行")
        os.kill(pid, signal.SIGTERM)
        for _ in range(140):
            if identity(pid) != old["identity"]:
                RECORD.unlink()
                return
            time.sleep(.25)
        raise RuntimeError("服务仍在停止中")
    if action == "stop":
        return
    prefs = json.loads(Path("config/settings.json").read_text())
    key = prefs["active"]
    if not key or Path(key).name != key or prefs.get("defaultEngine") != "llama":
        raise ValueError("工具或模型已切换")
    model = next(m for m in json.loads(Path("config/models.json").read_text())["models"] if m["id"] == key)
    cfg = json.loads(Path("config/profiles/llama", key + ".json").read_text())
    args = command(model, cfg, (ROOT / "models").resolve())
    check_port(cfg["port"])
    with Path("run/logs/llama.log").open("wb") as log:
        worker = subprocess.Popen(args, start_new_session=True, stdin=subprocess.DEVNULL,
                                  stdout=log, stderr=subprocess.STDOUT)
    try:
        born = identity(worker.pid)
        if not born:
            raise RuntimeError("无法核实 llama-server 身份")
        with tempfile.NamedTemporaryFile(mode="w", dir=RECORD.parent, delete=False) as out:
            temp = Path(out.name)
            json.dump(dict(pid=worker.pid, identity=born, key=key, model=cfg["modelId"], port=cfg["port"]), out)
        temp.replace(RECORD)
    except BaseException:
        worker.terminate()
        raise


if __name__ == "__main__":
    os.umask(0o077)
    try:
        with Path("run/splash.lock").open("a+b") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            run(sys.argv[1])
    except BlockingIOError:
        sys.exit("服务正在执行其他操作，请稍后重试。")
    except (RuntimeError, ValueError, OSError) as exc:
        sys.exit(str(exc))

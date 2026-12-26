"""Isolated terminal and snapshot checks using a loopback test worker."""
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

exe, fixture = [Path(a).resolve() for a in sys.argv[1:]]


def cli(*args, code=0):
    p = subprocess.run([exe, *args], input=b"", capture_output=True, env=env, timeout=12)
    assert p.returncode == code, (args, p.returncode, p.stderr)
    assert b"\x1b" not in p.stdout
    return p.stdout if not code else p.stderr


def memory_pressure():
    # Sparse metadata only. No real weights, network traffic or large allocation.
    import pty
    import select
    ram = json.loads(cli("doctor", "--json"))["ramGiB"]
    if not 4 <= ram <= 128:
        return
    marker = root / "models/large.gguf"
    with marker.open("wb") as file:
        file.truncate(1024 * 1024)
        if marker.stat().st_blocks:
            return
        size = int((32.8 if ram == 36 else ram * .9) * 2**30)
        file.truncate(size)
    assert marker.stat().st_blocks < 1024
    part = dict(role="weight", path=marker.name, size=size)
    item = dict(id="large", alias="demo", family="Example", files=[part])
    (config / "models.json").write_text(json.dumps(dict(models=[item])))
    (config / "settings.json").write_text(json.dumps(dict(language="zh-CN", defaultEngine="llama")))
    warning = json.loads(cli("serve", "large", "-d", "--json", code=5))
    assert "--allow-over-budget" in warning["error"] and "建议预算" in warning["error"]
    assert not json.loads(cli("ps", "--json"))["items"]
    import fcntl
    import struct
    import termios
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 12, 48, 0, 0))
    proc = subprocess.Popen([exe, "tui"], env=env, stdin=slave, stdout=slave, stderr=slave)

    def expect(text, keys=b""):
        if keys:
            os.write(master, keys)
        data = b""
        deadline = time.monotonic() + 8
        while text.encode() not in data:
            assert time.monotonic() < deadline, (text, data[-500:])
            if select.select([master], [], [], .1)[0]:
                data += os.read(master, 16384)
        return data

    try:
        expect("large")
        expect("启动引擎", b"s")
        report = expect("仍要启动", b"\r")
        assert "建议预算".encode() in report and f"内存 {ram:.1f} GiB".encode() in report
        expect("已取消操作", b"\x1b")
        assert not json.loads(cli("ps", "--json"))["items"]
        expect("启动引擎", b"s")
        expect("仍要启动", b"\r")
        expect("就绪", b"\r")
        expect("\033[?1049l", b"q")
        assert proc.wait(timeout=4) == 0
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        os.close(master)
        os.close(slave)
    assert json.loads(cli("serve", "large", "-d", "--json"))["reused"]
    hard = json.loads(cli("serve", "large", "-d", "--ctx", "8K", "--allow-over-budget", "--json", code=3))
    assert "超过内存" in hard["error"] and len(json.loads(cli("ps", "--json"))["items"]) == 1
    cli("stop", "--all")
    for _ in range(40):
        if not json.loads(cli("ps", "--json"))["items"]:
            break
        time.sleep(.1)
    assert not json.loads(cli("serve", "large", "-d", "--allow-over-budget", "--json")).get("reused")
    print(f"Memory confirmation OK: {size / 2**30:.1f} GiB sparse marker, {ram} GiB RAM")


def interactive():
    import fcntl
    import pty
    import select
    import struct
    import termios
    def settings():
        attrs = termios.tcgetattr(slave)
        # Darwin sets PENDIN on returning to canonical mode until the next read.
        attrs[3] &= ~getattr(termios, "PENDIN", 0)
        return attrs

    master, slave = pty.openpty()
    saved = settings()

    def resize(rows, cols):
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))

    resize(21, 84)
    proc = subprocess.Popen([exe, "tui"], env=env, stdin=slave, stdout=slave, stderr=slave)

    def expect(text, keys=b"", timeout=10):
        if keys:
            os.write(master, keys)
        data = b""
        deadline = time.monotonic() + timeout
        while text.encode() not in data:
            assert time.monotonic() < deadline, (text, data[-700:])
            if select.select([master], [], [], .1)[0]:
                data += os.read(master, 16384)
        assert b"\033]52;" not in data
        return data

    try:
        expect("sample")
        resize(30, 120)
        expect("Memory estimate")
        expect("Generation speed", b"0")
        expect("[5 min]", b"t")
        # A fresh full frame at the desktop Terminal size. Check the actual
        # coordinates, not just whether each title is present in the stream.
        resize(40, 98)
        frame = expect("\033[40;1H")
        rows = {int(row): re.sub(rb"\033\[[0-9;]*m", b"", line).decode()
                for row, line in re.findall(rb"\033\[(\d+);1H\033\[2K(.*?)\033\[0m", frame)}
        def find_title(label):
            return next((i, line.index(label)) for i, line in rows.items() if label in line)
        speed = find_title("Generation speed")
        power = find_title("System power")
        resources = find_title("Resources")
        tasks = find_title("Tasks")
        assert speed[1] == power[1] < resources[1] == tasks[1]
        assert speed[0] == resources[0] < power[0] <= tasks[0]
        assert 33 <= find_title("Services")[0] <= 36
        assert find_title("Peak")[0] < power[0] and find_title("Output today")[0] > tasks[0]
        resize(30, 120)
        expect("\033[30;1H")
        expect("Search models", b"5")
        expect("demo", b"/demo")
        expect("Fixture-4B-GGUF", b"\n")
        expect("Q4_K_M", b"\n")
        expect("Q8_0.gguf", b"v")
        expect("Enter Confirm   Esc Cancel", b"d")
        expect("No change", b"\x1b")
        expect("Engines", b"6")
        expect("Conversations", b"7")
        expect("Preferences", b"8")
        expect("Enter cycles", b"jjjjjj")
        expect("(auto)", b"\n")
        assert json.loads((config / "settings.json").read_text())["language"] == "auto"
        expect("简体中文", b"\n")
        assert json.loads((config / "settings.json").read_text())["language"] == "zh-CN"
        expect("English", b"\n")
        saved_config = json.loads((config / "settings.json").read_text())
        assert saved_config["language"] == "en-US" and saved_config["defaultEngine"] == "llama"
        expect("Theme", b"kkk")
        expect("Light", b"\n")
        expect("+-", b"j\n")
        assert json.loads((config / "tui.json").read_text())["ascii"]
        expect("Local models", b"1")
        expect("Keyboard shortcuts", b"?")
        expect("ModelIsle", b"?")
        expect("second", b"\033[B")
        expect("sample", b"\033[A")
        expect("Start via", b"s")
        expect("No change", b"\x1b")
        assert not json.loads(cli("daemon", "status", "--json"))["running"]
        resize(8, 32)
        expect("Resize")
        resize(24, 84)
        expect("sample")
        expect("Start via", b"\r")
        # Other letters leave the prompt open until Enter confirms it.
        expect("ready", b"nN\n")
        rows = json.loads(cli("tui", "--json"))["items"]
        ident = next(r["id"] for r in rows if r["section"] == "instances")
        # The model page must not offer another launch, even after switching pages.
        expect("X Stop   Enter View instance", b"1")
        expect("Stop instance", b"x")
        expect("No change", b"\x1b")
        expect("ready", b"s")
        active = json.loads(cli("ps", "--json"))["items"]
        assert [r["id"] for r in active] == [ident]
        expect("Stop instance", b"0x")
        expect("Request accepted", b"\r")
        for _ in range(70):
            if not json.loads(cli("ps", "--json"))["items"]:
                break
            time.sleep(.1)
        else:
            raise AssertionError("overview did not stop the instance")
        expect("S Start", b"1r")
        expect("Start via", b"s")
        expect("ready", b"\r")
        restarted = json.loads(cli("ps", "--json"))["items"]
        assert [r["id"] for r in restarted] == [ident]
        assert restarted[0]["generation"] != active[0]["generation"]
        print("Model stop, restart and duplicate guard passed", flush=True)
        expect("Health probe", b"l")
        expect("ready", b"\x1b")
        expect("> ", b"c")
        # The synthetic worker streams the same text back. Wait for a second prompt.
        expect("fixture", b"fixture")
        assert b"fixture" in expect("> _", b"\n")
        expect("ready", b"/exit\n")
        # "fixture" can also be the instance alias in a buffered frame.
        # Wait for the archived reply to appear before requesting deletion.
        expect("Assistant", b"7")
        expect("Delete conversation", b"x")
        # Old confirmation keys must never delete the conversation.
        expect("No change", b"yY\x1b")
        expect("ready", b"2")
        expect("Stop instance", b"x")
        expect("No change", b"\x1b")
        expect("Pause / resume", b"\t")
        expect("Cancel download", b"x")
        expect("Request accepted", b"\r")
        assert not json.loads(cli("downloads", "--json"))["items"]
        # A CLI job appears in the other client. Only a local test process is started.
        images = subprocess.run([exe, "image", "jobs", "--json"], capture_output=True, env=env, timeout=8)
        if b"Rebuild modelisled" not in images.stderr:
            assert images.returncode == 0, images.stderr
            # Headless image catalog uses the local synthetic manifest only.
            expect("Search models", b"5")
            expect("Studio-Canvas", b"i")
            expect("demo.Q4.gguf", b"\n")
            expect("Enter Confirm   Esc Cancel", b"d")
            expect("No change", b"\x1b")
            expect("Pause / resume", b"3")
            task = json.loads(cli("image", "generate", "slow", "-d", "--json"))["id"]
            expect("Move up next", b"\033[C")
            expect("Canvas", b"r")
            expect("Cancel image", b"x")
            expect("Request accepted", b"\r")
            assert json.loads(cli("image", "status", task, "--json"))["state"] == "cancelled"
        expect("Stop", b"2")
        expect("\033[?1049l", b"q")
        assert proc.wait(timeout=4) == 0
        assert settings() == saved
        assert json.loads(cli("ps", "--json"))["items"][0]["id"] == ident
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        os.close(master)
        os.close(slave)

    master, slave = pty.openpty()
    saved = settings()
    proc = subprocess.Popen([exe, "tui"], env=env, stdin=slave, stdout=slave, stderr=slave)
    try:
        expect("ModelIsle")
        expect("ready", b"2")
        expect("X Stop   Enter View instance", b"1")
        expect("Stop instance", b"x")
        expect("Request accepted", b"\r")
        expect("\033[?1049l", b"\x03")
        assert proc.wait(timeout=4) == 0 and settings() == saved
        for _ in range(40):
            if not json.loads(cli("ps", "--json"))["items"]:
                break
            time.sleep(.1)
        else:
            raise AssertionError("instance did not stop")
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        os.close(master)
        os.close(slave)


with tempfile.TemporaryDirectory(dir=None if os.name == "nt" else "/tmp") as tmp:
    root = Path(tmp)
    env = dict(os.environ, MODELISLE_HOME=tmp, LLM_STUDIO_HOME=str(root / "unused"),
               TERM="xterm-256color", HF_HUB_OFFLINE="1")
    cli("doctor", "--fix")
    config = root / ("config/windows" if os.name == "nt" else "config")
    (config / "settings.json").write_text(json.dumps(dict(language="en-US", defaultEngine="llama")))
    worker = root / "engines/llama.cpp" / ("llama-server" + exe.suffix)
    worker.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy(fixture, worker)
    (root / "models/demo.gguf").write_bytes(b"test")
    part = dict(role="weight", path="demo.gguf", size=4)
    models = [dict(id="sample", family="示例模型", files=[part], quant="Q4", alias="fixture"),
              dict(id="second", family="Unrecognized\x1b]52;blocked\x07", files=[part])]
    (config / "models.json").write_text(json.dumps(dict(models=models)))
    try:
        pending = config / "downloads.json"
        pending.write_text(json.dumps({"pending": [{"key": "pending-id", "model": {"id": "fixture/repo"}}]}))
        assert json.loads(cli("tui", "--json"))["items"][-1]["state"] == "paused"
        key = "hf-" + hashlib.sha256(b"fixture/repo/demo.Q4").hexdigest()[:20]
        file = dict(rfilename="demo.Q4.gguf", size=4, lfs={"sha256": hashlib.sha256(b"test").hexdigest()})
        info = dict(id="fixture/repo", sha="a" * 40, siblings=[file])
        pending.write_text(json.dumps({"pending": [dict(key=key, model=info, downloadProxyOverride="direct")]}))
        def cache(url, obj):
            digest = hashlib.sha256(("https://hf-mirror.com/api/models" + url).encode()).hexdigest()
            target = root / "cache/metadata" / ("cli-" + digest + ".json")
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(json.dumps(obj))

        repo = "sample/Fixture-4B-GGUF"
        cache("?search=demo&filter=gguf&limit=100", [dict(id=repo, downloads=4)])
        cache("/"+repo+"?blobs=true", dict(id=repo, sha="b"*40, siblings=[
            dict(file, rfilename="Fixture-4B.Q4_K_M.gguf", size=2**30),
            dict(file, rfilename="Fixture-4B.Q8_0.gguf", size=2048*2**30)]))
        art = "sample/Studio-Canvas"
        cache("?search=demo&filter=text-to-image&limit=100", [dict(id=art, downloads=2)])
        cache("/"+art+"?blobs=true", dict(info, id=art))
        profile = dict(id="art", name="Canvas", engine="sd", kind="checkpoint", model="models/demo.gguf")
        (config / "pictures.json").write_text(json.dumps(dict(profiles=[profile], selected="art")))
        server = root / "engines/images/sd" / ("sd-server" + exe.suffix)
        server.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(fixture, server)
        plain = cli("tui")
        assert plain == cli("tui", "--once") and b"sample" in plain
        assert b"|" in cli("tui", "--table")
        help_text = cli("tui", "--help")
        assert all(key in help_text for key in (b"--once", b"Enter", b"Esc"))
        rows = json.loads(cli("tui", "--json"))["items"]
        assert rows[0]["state"] == "stopped" and rows[1]["name"] == "示例模型"
        assert json.loads(cli("tui", "--bad", "--json", code=2))["code"] == 2
        assert not json.loads(cli("daemon", "status", "--json"))["running"]
        if os.name == "posix":
            interactive()
            memory_pressure()
            print("Terminal controls, reconnect and restoration OK")
    finally:
        if json.loads(cli("daemon", "status", "--json"))["running"]:
            subprocess.run([exe, "stop", "--all"], env=env, capture_output=True, timeout=8)
            subprocess.run([exe, "daemon", "stop"], env=env, capture_output=True, timeout=8)

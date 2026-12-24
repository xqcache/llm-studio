"""Start/stop this local Splash installation without touching other services."""
import contextlib
import hashlib
import stat
from datetime import datetime, timedelta
import re
import ctypes as C
import errno
import fcntl
import http.client
import json
import os
from pathlib import Path
import signal
try:
    import sqlite3
except ImportError:
    sqlite3 = None
DatabaseError = sqlite3.Error if sqlite3 else RuntimeError
import socket
import struct
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

ROOT = Path(__file__).resolve().parent

BASE = ROOT.parent.parent
CONFIG = BASE / "config"
RUN = BASE / "run"
PIDFILE = RUN / "splash.pid"
LOG = RUN / "logs/splash.log"
PYTHON = str(ROOT / "python/bin/python3")
LAUNCHER = str(ROOT / "install/launcher.py")
ENGINE = str(ROOT / "engine/splash")
DIRECT = urllib.request.build_opener(urllib.request.ProxyHandler({}))
HOST = "127.0.0.1"
NAME, PORT, URL, MODEL_ID = "", 0, "", ""
class Error(Exception):
    pass


# macOS SDK <sys/proc_info.h>: PROC_PIDTBSDINFO (3), struct proc_bsdinfo.
class BSDInfo(C.Structure):
    _fields_ = [
        ("flags", C.c_uint32), ("status", C.c_uint32), ("exit_status", C.c_uint32),
        ("pid", C.c_uint32), ("ppid", C.c_uint32), ("uid", C.c_uint32),
        ("ids_and_reserved", C.c_uint32 * 6), ("names", C.c_char * 48),
        ("tty_and_nice", C.c_uint32 * 6),
        ("seconds", C.c_uint64), ("microseconds", C.c_uint64),
    ]


if sys.platform == "darwin":
    PROC = C.CDLL("/usr/lib/libproc.dylib", use_errno=True)
    PROC.proc_pidinfo.argtypes = (C.c_int, C.c_int, C.c_uint64, C.c_void_p, C.c_int)
    PROC.proc_pidinfo.restype = C.c_int
    SYS = C.CDLL(None, use_errno=True)
    SYS.sysctl.argtypes = (
        C.POINTER(C.c_int), C.c_uint, C.c_void_p, C.POINTER(C.c_size_t),
        C.c_void_p, C.c_size_t,
    )
    SYS.sysctl.restype = C.c_int


def identity(pid):
    info = BSDInfo()
    C.set_errno(0)
    size = PROC.proc_pidinfo(pid, 3, 0, C.byref(info), C.sizeof(info))
    if size <= 0:
        error = C.get_errno()
        if error in (errno.ESRCH, errno.ENOENT):
            return None
        raise Error(f"Cannot verify PID {pid}: {os.strerror(error) if error else 'no process information'}")
    if size != C.sizeof(info) or info.pid != pid:
        raise Error(f"Unexpected process metadata for PID {pid}")
    if info.status == 5:  # SZOMB: already exited.
        return None
    return (info.uid, info.seconds, info.microseconds)


def arguments(pid):
    # <sys/sysctl.h>: CTL_KERN (1), KERN_PROCARGS2 (49). Read real argv,
    # not the unquoted, potentially ambiguous output of ps.
    mib = (C.c_int * 3)(1, 49, pid)
    data = C.create_string_buffer(os.sysconf("SC_ARG_MAX"))
    size = C.c_size_t(C.sizeof(data))
    if SYS.sysctl(mib, len(mib), data, C.byref(size), None, 0) != 0:
        return []
    raw = data.raw[:size.value]
    if len(raw) < 5:
        return []
    count = struct.unpack_from("=i", raw)[0]
    argv_offset = raw.find(b"\0", 4)
    if count <= 0 or argv_offset < 0:
        return []
    return [os.fsdecode(x) for x in raw[argv_offset + 1:].lstrip(b"\0").split(b"\0", count)[:count]]


def option(argv, flag, value):
    return argv.count(flag) == 1 and argv[argv.index(flag) + 1:argv.index(flag) + 2] == [str(value)]


def owned_command(argv):
    if not argv or argv[0] != PYTHON:
        return False
    if argv[1:5] == ["-s", "-u", LAUNCHER, "serve"]:
        return (option(argv, "--model", NAME) and option(argv, "--port", PORT)
                and option(argv, "--host", HOST))
    if argv[1:5] == ["-u", "-P", "-m", "server.server"]:
        return (option(argv, "--model", NAME) and option(argv, "--port", PORT)
                and option(argv, "--binary", ENGINE))
    return False


@contextlib.contextmanager
def locked():
    RUN.mkdir(mode=0o700, exist_ok=True)
    fd = os.open(RUN / "splash.lock", os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600)
    with os.fdopen(fd, "r+b") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        yield
    # Do not unlink the lock file. Closing releases the kernel lock.


def save(pid, born):
    fd, path = tempfile.mkstemp(prefix=".splash.pid.", dir=RUN)
    try:
        with os.fdopen(fd, "w") as file:
            json.dump({"pid": pid, "identity": list(born), "model": NAME, "port": PORT, "key": MODEL_ID}, file)
            file.write("\n")
        os.replace(path, PIDFILE)
    finally:
        Path(path).unlink(missing_ok=True)


def managed():
    try:
        raw = PIDFILE.read_text().strip()
    except FileNotFoundError:
        return None
    record = json.loads(raw)
    if isinstance(record, dict):
        endpoint(record["model"], record["port"], record["key"])
    legacy = type(record) is int
    pid = record if legacy else record.get("pid") if isinstance(record, dict) else None
    if type(pid) is not int or not 1 < pid <= 2147483647:
        raise Error("Invalid Splash PID record; no process was touched.")
    observed = identity(pid)
    if legacy:
        if observed is None:
            PIDFILE.unlink(missing_ok=True)
            return None
        # Older scripts only stored the PID. Adopt only this exact installation.
        if observed[0] != os.getuid() or not owned_command(arguments(pid)) or identity(pid) != observed:
            raise Error(f"Legacy PID {pid} is not a verified Splash process; no process was touched.")
        save(pid, observed)
        return pid, observed
    stored = record.get("identity")
    if not isinstance(stored, list) or len(stored) != 3 or any(type(v) is not int for v in stored):
        raise Error("Invalid Splash identity record; no process was touched.")
    if observed != tuple(stored):
        PIDFILE.unlink(missing_ok=True)
        return None
    if observed[0] != os.getuid():
        raise Error(f"PID {pid} does not belong to this user.")
    return pid, observed


def check_port():
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
        probe.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            probe.bind((HOST, PORT))
        except OSError as exc:
            raise Error(f"{HOST}:{PORT} is not available: {exc.strerror}") from exc



def endpoint(name,port,key):
    global NAME,PORT,URL,MODEL_ID
    NAME,PORT,MODEL_ID = name,int(port),key
    URL = f"http://{HOST}:{PORT}/"


def config(name):
    return json.loads((CONFIG / (name + ".json")).read_text())


def command(worker=None):
    settings = config("settings") if worker is None else worker["settings"]
    active = settings["active"]
    model = next((m for m in config("models")["models"] if m["id"] == active), None)
    if not model:
        raise Error("No model selected")
    key = model["id"]
    if not key or not all(c.isalnum() or c in "-_" for c in key):
        raise Error("Invalid model identifier")
    options = config("profiles/" + key) if worker is None else worker["profile"]
    endpoint(model.get("alias") or key, options["port"], key)
    models = (BASE / "models").resolve()

    def file(rel):
        path = (models / rel).resolve()
        if not path.is_relative_to(models) or not path.is_file() or not path.stat().st_size:
            raise Error(f"Missing or invalid model file: {path}")
        return path

    weights = []
    projection = None
    for entry in model["files"]:
        if entry["role"] == "vision" and not options["vision"]:
            continue
        path = file(entry["path"])
        if path.stat().st_size != entry["size"]:
            raise Error(f"File size mismatch: {path}")
        if entry["role"] == "weight":
            weights.append(path)
        elif entry["role"] == "vision":
            projection = path
    if not weights:
        raise Error("No model weights")
    args = [PYTHON, "-s", "-u", LAUNCHER, "serve", "--model", NAME, "--model-dir", str(weights[0]),
            "--host", HOST, "--port", str(PORT), "--max-context", options["maxContext"],
            "--max-memory", options["maxMemory"], "--kv-format", options["kvFormat"],
            "--max-concurrent-requests", str(options["maxConcurrentRequests"]),
            "--verify-rows", options["verifyRows"], "--idle-release",options["idleRelease"],
            "--shutdown-timeout", "10s"]
    if model["family"] in ("Qwen4-35B-A3B","Qwen3.8-Flash-Next"):
        args += ["--ple-memory",options["pleMemory"],"--sparse-kv-memory",options["sparseKvMemory"]]
    if model["family"] not in ("Qwen3.8-27B", "Flint"):
        args += ["--expert-memory", options["expertMemory"]]
    if options["vision"]:
        if not projection:
            raise Error("Vision is enabled but the projector is missing")
        args += ["--mmproj",str(projection)]
    else:
        args.append("--language-only")
    if model.get("draft") and options.get("draftEnabled", True):
        draft = model["draft"]
        for f in ("config.json","model.safetensors"):
            file(draft + "/" + f)
        args += ["--draft-model",str(models / draft)]
    if options["offline"]:
        args.append("--offline")
    for key, flag, default in (("maxCacheDisk", "--max-cache-disk", "auto"),
                               ("maxCacheDiskWrites", "--max-cache-disk-writes", "0")):
        value = options.get(key, default)
        if value != default:
            if not isinstance(value, str) or not re.fullmatch(r"[1-9][0-9]{0,5}G", value):
                raise Error("Invalid SSD cache limit")
            args += [flag, value]
    if options["persistentCache"]:
        args += ["--persistent-cache","--cache-dir",str(Path(settings["cache"]).expanduser())]
    from install import launcher
    launcher.parse_args(args[4:])
    return args


# The same collector runs before rotation and on demand from Studio. Only
# counters, local hour keys and file cursors are retained, never request text.
_CLOCK = re.compile(rb"^([0-2]\d):([0-5]\d):([0-5]\d) ")
_END = re.compile(
    r"^(?:Done|Cancelled) · (?:request \d+ · )?input ([\d,]+) · cached ([\d,]+) · "
    r"(?:deduplicated [\d,]+ · )?output ([\d,]+)(?: · |$)"
)


def collect_log(file, state, cursors):
    info = os.fstat(file.fileno())
    born = getattr(info, "st_birthtime_ns", int(getattr(info, "st_birthtime", 0) * 1e9))
    key = f"{info.st_dev}:{info.st_ino}:{born}"
    offset = state["cursors"].get(key, 0)
    if not 0 <= offset <= info.st_size:
        raise ValueError("Log truncated, retaining existing statistics")
    file.seek(offset)
    # Take a finite snapshot. A trailing partial line is retried on the next read.
    tail = file.read(info.st_size - offset)
    length = tail.rfind(b"\n") + 1
    cursors[key] = offset + length
    if not length:
        return
    # Splash emits local HH:MM:SS without the date. Walk back from the last
    # write, including non-request lines as evidence of midnight crossings.
    day = datetime.fromtimestamp(info.st_mtime).date()
    later = 86400
    for line in reversed(tail[:length].splitlines()):
        stamp = _CLOCK.match(line)
        if not stamp:
            continue
        hour, minute, second = map(int, stamp.groups())
        seconds = hour * 3600 + minute * 60 + second
        if seconds > later + 12 * 3600:
            day -= timedelta(days=1)
        later = seconds
        if not line.startswith((b"Done ", b"Cancelled "), stamp.end()):
            continue
        match = _END.match(line[stamp.end():].decode("utf-8", "replace"))
        if not match:
            continue
        prompt, cached, output = (int(n.replace(",", "")) for n in match.groups())
        bucket = state["hours"].setdefault(f"{day.isoformat()}T{hour:02d}", [0, 0, 0, 0])
        for i, value in enumerate((prompt, output, cached, 1)):
            bucket[i] += value


def update_usage():
    if not sqlite3:
        raise Error("SQLite module unavailable in Splash Python")
    folder = BASE / "data"
    folder.mkdir(mode=0o700, parents=True, exist_ok=True)
    with contextlib.closing(sqlite3.connect(folder / "studio.db", timeout=5)) as db, db:
        db.execute("PRAGMA journal_mode=WAL")
        db.execute("BEGIN IMMEDIATE")
        if db.execute("PRAGMA user_version").fetchone()[0] > 1:
            raise ValueError("Unsupported Studio database")
        db.execute("CREATE TABLE IF NOT EXISTS token_usage(engine TEXT,hour TEXT,input INTEGER,"
                   "output INTEGER,cached INTEGER,requests INTEGER,revision INTEGER,PRIMARY KEY(engine,hour))")
        db.execute("CREATE TABLE IF NOT EXISTS usage_state(engine TEXT PRIMARY KEY,session TEXT,"
                   "cursor TEXT,revision INTEGER)")
        saved = db.execute("SELECT cursor,revision FROM usage_state WHERE engine='splash'").fetchone()
        legacy = RUN / "usage/splash.json"
        state = {"hours": {}, "cursors": json.loads(saved[0]) if saved else {}}
        if not saved and legacy.exists():
            state = json.loads(legacy.read_text())
            if state.get("version") != 1 or not isinstance(state["hours"], dict):
                raise ValueError("Unknown usage format")
        current = {}
        for path in (LOG.with_suffix(".previous.log"), LOG):
            try:
                with path.open("rb") as file:
                    collect_log(file, state, current)
            except FileNotFoundError:
                continue
        updated = dict(state["cursors"])
        for key, offset in current.items():
            updated.pop(key, None)
            updated[key] = offset
        if saved and updated == state["cursors"]:
            return
        for hour, values in state["hours"].items():
            datetime.strptime(hour, "%Y-%m-%dT%H")
            if len(values) != 4 or any(type(v) is not int or v < 0 for v in values):
                raise ValueError("Invalid usage counters")
            db.execute("INSERT INTO token_usage VALUES('splash',?,?,?,?,?,?) "
                       "ON CONFLICT(engine,hour) DO UPDATE SET input=input+excluded.input,"
                       "output=output+excluded.output,cached=cached+excluded.cached,"
                       "requests=requests+excluded.requests,revision=excluded.revision", (hour, *values, saved[1]+1 if saved else 1))
        # Commit the log checkpoint together with its deltas, including partial lines.
        cursor = json.dumps(dict(list(updated.items())[-6:]))
        db.execute("INSERT INTO usage_state VALUES('splash','',?,1) ON CONFLICT(engine) "
                   "DO UPDATE SET cursor=excluded.cursor,revision=revision+1", (cursor,))


def spawn():
    args = command()
    check_port()
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
    if "--offline" in args:
        env.update(HF_HUB_OFFLINE="1",HF_HUB_DISABLE_TELEMETRY="1")
    LOG.parent.mkdir(exist_ok=True)
    if LOG.exists():
        try:
            update_usage()
        except (Error, OSError, ValueError, TypeError, KeyError, IndexError, DatabaseError) as exc:
            print(f"Usage update failed: {exc}", file=sys.stderr)
        LOG.replace(LOG.with_suffix(".previous.log"))
    with LOG.open("wb") as log:
        child = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=log,
                                 stderr=subprocess.STDOUT, start_new_session=True, env=env)
    born = identity(child.pid)
    if born is None:
        raise Error(f"Splash exited during launch. See {LOG}")
    try:
        save(child.pid, born)
    except OSError:
        if identity(child.pid) == born:
            child.terminate()
        raise
    # A separate sampler follows this exact service, even after the GUI closes.
    # An older app without a meter must still be able to serve.
    # The running app and its helper must use the same storage format.
    meter = (Path(sys.argv[2]) if len(sys.argv) == 3 and sys.argv[1] in ("start", "launch")
             else Path("/Applications/ModelIsle.app/Contents/MacOS/llm-energy"))
    if meter.is_file():
        key = f"splash-{child.pid}-{born[1]}-{born[2]}"
        try:
            subprocess.Popen([str(meter), "splash", key], cwd=BASE, stdin=subprocess.DEVNULL,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                             env=dict(os.environ, MODELISLE_HOME=str(BASE)), start_new_session=True)
        except OSError as exc:
            print(f"Energy sampling unavailable: {exc}", file=sys.stderr)
    return child.pid, born


def ready(pid):
    request = urllib.request.Request(URL + "ready")
    if key := os.environ.get("SPLASH_API_KEY"):
        request.add_header("Authorization", f"Bearer {key}")
    try:
        with DIRECT.open(request, timeout=2) as response:
            if response.status != 200:
                return False
            response.read(65536)
    except (OSError, http.client.HTTPException):
        return False
    listener = subprocess.run(
        ["/usr/sbin/lsof", "-a", "-p", str(pid), "-nP", f"-iTCP@{HOST}:{PORT}",
         "-sTCP:LISTEN", "-t"], capture_output=True, text=True, timeout=5,
    )
    return listener.returncode == 0 and str(pid) in listener.stdout.splitlines()


def wait_ready(pid, born, timeout=300):
    print(f"Waiting for Splash (PID {pid}); first load can take a few minutes.\nLog: {LOG}", flush=True)
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if identity(pid) != born:
            with locked():
                # Never remove a record written by a concurrent new start.
                managed()
            raise Error(f"Splash exited before it was ready. See {LOG}")
        if ready(pid) and identity(pid) == born:
            print(f"Splash is ready: {URL}", flush=True)
            return
        time.sleep(2)
    raise Error(f"Splash was not ready after {timeout} seconds. Left it running; see {LOG}")


def start():
    with locked():
        session = managed() or spawn()
    # The lock is now free, so stop works during model loading.
    wait_ready(*session)


def stop():
    with locked():
        session = managed()
        if session is None:
            print("Splash is not running from this installation.")
            return
        pid, born = session
        if not owned_command(arguments(pid)):
            if identity(pid) != born:
                PIDFILE.unlink(missing_ok=True)
                print("Splash is already stopped.")
                return
            raise Error(f"PID {pid} did not match this Splash command; no process was stopped. Retry if it is launching.")
        # Check identity immediately before signaling, including after argv reads.
        if identity(pid) == born:
            try:
                os.kill(pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
        deadline = time.monotonic() + 35
        while identity(pid) == born:
            if time.monotonic() >= deadline:
                raise Error(f"Splash is still shutting down (PID {pid}); retry shortly.")
            time.sleep(0.25)
        PIDFILE.unlink(missing_ok=True)
        print("Splash stopped.")



_CACHE_DATA = ("kv.records", "kv.slots", "state.records", "state.slots")


def cache_files(expected=None):
    # Bind confirmation to the exact directory and files the user previewed.
    with contextlib.ExitStack() as stack:
        def opened(name, flags, parent=None):
            fd = os.open(name, flags | os.O_NOFOLLOW, dir_fd=parent)
            stack.callback(os.close, fd)
            return fd

        if expected is not None:
            guard = opened(RUN / "splash.lock", os.O_RDWR | os.O_CREAT)
            fcntl.flock(guard, fcntl.LOCK_EX | fcntl.LOCK_NB)
            if PIDFILE.exists():
                raise Error("服务尚未完全停止，请稍后重试")
        root = Path(config("settings")["cache"]).expanduser()
        if not root.is_absolute() or root == Path("/") or ".." in root.parts:
            raise Error("缓存目录无效")
        result = dict(path=str(root), groups=0, disk=0, diskKv=0, diskState=0, allocated=0)
        directory = os.O_RDONLY | os.O_DIRECTORY
        try:
            base = opened("/", directory)
            for part in root.parts[1:]:
                base = opened(part, directory, base)
        except FileNotFoundError:
            if expected is not None:
                raise Error("目录已变更，请重新检查")
            return result
        result["available"] = os.fstatvfs(base).f_bavail * os.fstatvfs(base).f_frsize
        fingerprint = hashlib.sha256(os.fsencode(root))
        targets = []
        checked_paths = []
        for group in sorted(os.listdir(base)):
            if not re.fullmatch("[0-9a-f]{32}", group):
                continue
            sub = opened(group, directory, base)
            names = set(os.listdir(sub))
            if not names.intersection(_CACHE_DATA):
                continue
            if (names.difference(_CACHE_DATA, {"lock", "serving"}) or "lock" not in names
                    or not set(_CACHE_DATA).issubset(names)):
                raise Error("缓存目录中有无法识别或不完整的文件，已取消操作")
            result["groups"] += 1
            for name in sorted(names):
                info = os.stat(name, dir_fd=sub, follow_symlinks=False)
                if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1 or info.st_uid != os.getuid():
                    raise Error("缓存文件类型或归属异常，已取消操作")
                identity = (info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns)
                fingerprint.update(repr((group, name, identity)).encode())
                if expected is not None:
                    checked_paths.append(str(root / group / name))
                    fd = opened(name, os.O_RDWR | os.O_NONBLOCK, sub)
                    if not os.path.samestat(info, os.fstat(fd)):
                        raise Error("缓存文件已变更")
                    try:
                        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
                    except OSError as exc:
                        raise Error("缓存仍被占用，已取消清理") from exc
                if name not in _CACHE_DATA:
                    continue
                targets.append((sub, name, info))
                result["disk"] += info.st_size
                result["diskKv" if name.startswith("kv.") else "diskState"] += info.st_size
                result["allocated"] += info.st_blocks * 512
        result["token"] = fingerprint.hexdigest()
        if expected is not None:
            if not targets or expected != result["token"] or PIDFILE.exists():
                raise Error("缓存或运行状态已变更，请重新确认")
            # Detect even readers without advisory locks. Our own descriptors
            # must appear, otherwise availability could not be verified.
            check = subprocess.run(["/usr/sbin/lsof", "-nP", "-Fp", "--", *checked_paths],
                                   capture_output=True, text=True, timeout=8)
            owners = {line for line in check.stdout.splitlines() if line.startswith("p")}
            if check.returncode or owners != {f"p{os.getpid()}"}:
                raise Error("缓存文件正在使用或无法核实占用，请稍后重试")
            for sub, name, info in targets:
                current = os.stat(name, dir_fd=sub, follow_symlinks=False)
                if (not os.path.samestat(info, current) or current.st_nlink != 1
                        or current.st_mtime_ns != info.st_mtime_ns or current.st_size != info.st_size):
                    raise Error("缓存文件已变更，请重新检查")
            # Leave synchronization files in place so the engine uses the same locks.
            for sub, name, _ in targets:
                os.unlink(name, dir_fd=sub)
        return result


def launch():
    with locked():
        if managed():
            raise Error("This installation is already running")
        spawn()


if __name__ == "__main__":
    os.umask(0o077)
    if sys.platform != "darwin" and sys.argv[1:] != ["usage"]:
        sys.exit("Splash service requires macOS")
    try:
        action = sys.argv[1]
        if action == "worker":
            # Keep the child attached to modelisled, without a second
            # supervisor or a global PID file shared by different contexts.
            args = command(json.loads(sys.argv[2]))
            env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
            if "--offline" in args:
                env.update(HF_HUB_OFFLINE="1", HF_HUB_DISABLE_TELEMETRY="1")
            os.execve(args[0], args, env)
        elif action == "cache-info":
            print(json.dumps(cache_files()))
        elif action == "cache-clear":
            print(json.dumps(cache_files(sys.argv[2])))
        elif action == "check":
            print(json.dumps(command(),ensure_ascii=False))
        else:
            {"start":start, "launch":launch, "stop":stop, "usage":update_usage}[action]()
    except (Error, OSError, ValueError, TypeError, KeyError, IndexError, DatabaseError, subprocess.TimeoutExpired) as exc:
        print(exc, file=sys.stderr)
        sys.exit(1)

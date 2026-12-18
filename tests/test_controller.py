import datetime
import fcntl
import json
import os
import shutil
import socket
import sqlite3
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1]


class ControllerTest(unittest.TestCase):
    """Never start a real engine. A disposable loopback server replaces the launcher."""
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.base = Path(self.temp.name)
        self.root = self.base / "engines/splash"
        for directory in ("engines/splash/install","engines/splash/python/bin","config/profiles","models","run"):
            (self.base / directory).mkdir(parents=True)
        for file in ("start.sh","stop.sh","splash-control.py"):
            shutil.copy2(SOURCE / "scripts" / file,self.root / file)
        (self.root / "python/bin/python3").symlink_to(SOURCE.parent / "engines/splash/python/bin/python3")
        (self.root / "install/__init__.py").touch()
        (self.root / "install/launcher.py").write_text("""
def parse_args(_): pass
if __name__ == '__main__':
    import sys,http.server,os,time,json,signal
    signal.alarm(30)
    class TestHandler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            self.send_response(200)
            self.end_headers()
            ticks = int(time.monotonic() * 10)
            self.wfile.write(json.dumps(dict(ready=True,instance=dict(pid=os.getpid()),
                metrics=dict(prefill_input_tokens=12,decode_output_tokens=ticks,
                             prefill_wall_ms=50,decode_wall_ms=ticks*100))).encode())
    time.sleep(float(os.getenv('STUDIO_TEST_WAIT','0')))
    http.server.HTTPServer(('127.0.0.1',int(sys.argv[sys.argv.index('--port')+1])),TestHandler).serve_forever()
""")
        self.port = 8123
        if not self._testMethodName.startswith("test_cache_"):
            with socket.socket() as s:
                s.bind(("127.0.0.1",0))
                self.port=s.getsockname()[1]
        model=dict(alias="local/test",family="Qwen4-35B-A3B",id="test",
                   files=[dict(role="weight",path="stub.gguf",size=4)])
        (self.base/"models/stub.gguf").write_bytes(b"GGUF")
        self.save("config/models.json",dict(models=[model]))
        self.save("config/settings.json",dict(models=str(self.base/"models"),active="test"))
        self.save("config/profiles/test.json",dict(port=self.port,maxContext="512K",maxMemory="27G",
                  sparseKvMemory="768M",expertMemory="auto",pleMemory="auto",kvFormat="nvfp4",
                  maxConcurrentRequests=1,verifyRows="auto",idleRelease="30m",vision=False,offline=True,persistentCache=False))
        self.pid=self.base/"run/splash.pid"

    def save(self,key,data):
        (self.base/key).write_text(json.dumps(data))

    def call(self, action, check=True, wait=0, extra=()):
        return subprocess.run([sys.executable,"-B",str(self.root/"splash-control.py"),action,*extra],
                              env=dict(os.environ,STUDIO_TEST_WAIT=str(wait)),check=check,
                              capture_output=True,timeout=15,text=True)

    def tearDown(self):
        if self.pid.exists():
            self.call("stop",check=False)
        self.temp.cleanup()

    def test_draft_switch(self):
        registry = "config/models.json"
        models = json.loads((self.base/registry).read_text())
        folder = "_shared/DFlash2/demo"
        models["models"][0]["draft"] = folder
        self.save(registry, models)
        directory = self.base/"models"/folder
        directory.mkdir(parents=True)
        for name in ("model.safetensors", "config.json"):
            (directory/name).write_bytes(b"{}")
        args = json.loads(self.call("check").stdout)
        self.assertEqual(args[args.index("--draft-model")+1], str(directory.resolve()))
        key = "config/profiles/test.json"
        profile = json.loads((self.base/key).read_text())
        profile["draftEnabled"] = False
        self.save(key, profile)
        (directory/"model.safetensors").unlink()
        self.assertNotIn("--draft-model", json.loads(self.call("check").stdout))
        profile["draftEnabled"] = True
        self.save(key, profile)
        self.assertNotEqual(self.call("check", check=False).returncode, 0)

    def test_cache_options(self):
        name = "config/profiles/test.json"
        profile = json.loads((self.base/name).read_text())
        original = json.loads(self.call("check").stdout)
        self.assertNotIn("--max-cache-disk", original)
        profile.update(maxCacheDisk="64G", maxCacheDiskWrites="75G")
        self.save(name,profile)
        args = json.loads(self.call("check").stdout)
        self.assertEqual(args[args.index("--max-cache-disk")+1], "64G")
        self.assertEqual(args[args.index("--max-cache-disk-writes")+1], "75G")
        profile.update(maxCacheDiskWrites="-1G")
        self.save(name,profile)
        self.assertNotEqual(self.call("check",check=False).returncode,0)

    def test_cache_clear(self):
        cache = self.base.resolve()/"cache"
        self.save("config/settings.json",dict(cache=str(cache)))
        group = cache/("a"*32)
        group.mkdir(parents=True)
        for name in ("lock","serving","kv.records","kv.slots","state.records","state.slots"):
            (group/name).write_bytes(b"test")
        other = cache/"unknown"
        other.write_bytes(b"keep")
        def inspect():
            return json.loads(self.call("cache-info").stdout)
        token = inspect()["token"]
        self.assertEqual(inspect()["diskKv"],8)
        def refused():
            result = self.call("cache-clear",check=False,extra=[token])
            self.assertNotEqual(result.returncode,0)
            self.assertTrue((group/"kv.records").is_file())
        self.pid.write_text("0")
        refused()
        self.pid.unlink()
        for path in (group/"serving",group/"lock",group/"state.slots",self.base/"run/splash.lock"):
            with path.open("r+") as f:
                fcntl.flock(f,fcntl.LOCK_EX)
                refused()
        with (group/"kv.slots").open("rb"):
            refused()
        with (group/"lock").open("r+") as f:
            fcntl.lockf(f,fcntl.LOCK_EX)
            refused()
        (group/"kv.slots").write_bytes(b"more data")
        refused()
        (group/"unknown").touch()
        refused()
        (group/"unknown").unlink()
        (group/"state.records").unlink()
        (group/"state.records").symlink_to(other)
        self.assertNotEqual(self.call("cache-info",check=False).returncode,0)
        refused()
        (group/"state.records").unlink()
        (group/"state.records").write_bytes(b"ok")
        result = self.call("cache-clear",check=False,extra=[inspect()["token"]])
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertEqual(inspect()["disk"],0)
        self.assertEqual(other.read_bytes(),b"keep")
        self.assertEqual(set(p.name for p in group.iterdir()),{"lock","serving"})

    def test_usage(self):
        log=self.base/"run/logs/splash.log"
        log.parent.mkdir()
        data=self.base/"data/studio.db"
        def hours():
            with sqlite3.connect(data) as db:
                return {r[0]:list(r[1:]) for r in db.execute(
                    "SELECT hour,input,output,cached,requests FROM token_usage WHERE engine='splash'")}
        end="Done · request 1 · input 1,200 · cached 800 · deduplicated 4 · output 50"
        cancel="Cancelled · request 2 · input 20 · cached 5 · output 9"
        log.write_text("23:59:54 Started · request 1 · input 1,200 · cached 800\n"
                       f"23:59:57 {end}\n00:00:01 Error · request 3\n00:00:10 {cancel}")
        ts=datetime.datetime(2026,1,1,0,0,10).timestamp()
        os.utime(log,(ts,ts))
        self.call("usage")
        self.assertEqual(hours(),{"2025-12-31T23":[1200,50,800,1]})
        with log.open("a") as f:
            f.write("\n")
        os.utime(log,(ts,ts))
        self.call("usage")
        first=hours()
        self.call("usage")
        self.assertEqual(hours(),first)
        log.rename(log.with_suffix(".previous.log"))
        log.write_text(f"00:00:11 {end}\n")
        os.utime(log,(ts+1,ts+1))
        self.call("usage")
        self.assertEqual(hours(),
                         {"2025-12-31T23":[1200,50,800,1],"2026-01-01T00":[1220,59,805,2]})
        self.assertNotIn(b"Done ",data.read_bytes())
        self.assertFalse((self.base/"run/usage/splash.json").exists())

    def test_usage_upgrade(self):
        legacy=self.base/"run/usage/splash.json"
        legacy.parent.mkdir()
        old={"version":1,"hours":{"2026-02-01T01":[30,40,10,1]},"cursors":{}}
        legacy.write_text(json.dumps(old))
        self.call("usage")
        self.call("usage")
        self.assertEqual(json.loads(legacy.read_text()), old)
        with sqlite3.connect(self.base/"data/studio.db") as db:
            self.assertEqual(db.execute("SELECT sum(input),sum(output) FROM token_usage").fetchone(),(30,40))
            self.assertEqual(db.execute("PRAGMA integrity_check").fetchone(), ("ok",))

    def test_meter_lifecycle(self):
        binary = Path(os.getenv("LLM_STUDIO_TEST_METER", SOURCE.parent / "build/.cmake/llm-energy"))
        if not binary.is_file():
            self.skipTest("Build llm-energy first")
        # The meter rejects a process whose executable is outside this installation.
        # Use a private copy of the interpreter for the temporary HTTP service.
        interpreter = self.root / "python/bin/python3"
        source = interpreter.resolve()
        interpreter.unlink()
        shutil.copy2(source, interpreter)
        (self.root / "python/lib").symlink_to(SOURCE.parent / "engines/splash/python/lib")
        meter = binary.resolve()
        self.call("start", extra=(str(meter),))
        proc = json.loads(self.pid.read_text())
        uid, sec, usec = proc["identity"]
        key = f"splash-{proc['pid']}-{sec}-{usec}"
        data = self.base / "data/studio.db"
        def sample(field):
            for _ in range(80):
                record = {}
                if data.exists():
                    try:
                        with sqlite3.connect(data) as db:
                            row=db.execute("SELECT meta FROM inference_sessions WHERE id=?", (key,)).fetchone()
                            if row:
                                record=json.loads(row[0])
                                record["days"]={d:json.loads(m) for d,m in db.execute(
                                    "SELECT day,metrics FROM energy_daily WHERE session=?", (key,))}
                    except sqlite3.OperationalError:
                        pass
                if record.get(field):
                    return record
                time.sleep(.1)
            self.fail(f"Missing {field} in {record}")
        item = sample("days")
        self.assertEqual(item["model"], "test")
        env = dict(os.environ, LLM_STUDIO_HOME=str(self.base))
        duplicate = subprocess.run([meter,"splash",key],env=env,timeout=3)
        self.assertEqual(duplicate.returncode,0)
        self.assertNotEqual(subprocess.run([meter,"splash",key+"0"],env=env,timeout=3).returncode,0)
        time.sleep(2.2)
        self.call("stop")
        final = sample("finished")
        self.assertNotIn("live", final)
        self.assertGreater(sum(d.get("output",0) for d in final["days"].values()),0)
        with sqlite3.connect(data) as db:
            self.assertEqual(db.execute("SELECT count(*) FROM inference_sessions WHERE engine='splash'").fetchone(),(1,))

    def test_start_stop(self):
        self.call("start")
        first=self.pid.read_text()
        self.call("start")
        self.assertEqual(self.pid.read_text(),first)
        self.call("stop")
        self.call("stop")
        self.assertFalse(self.pid.exists())

    def test_stop_while_loading(self):
        self.call("launch",wait=6)
        time.sleep(.25)
        self.call("stop")
        self.assertFalse(self.pid.exists())

    def test_conflict(self):
        with socket.socket() as s:
            s.bind(("127.0.0.1",self.port));s.listen()
            p=self.call("launch",check=False)
            self.assertNotEqual(p.returncode,0)
            self.assertFalse(self.pid.exists())

    def test_missing(self):
        (self.base/"models/stub.gguf").unlink()
        self.assertNotEqual(self.call("check",check=False).returncode,0)
        self.assertFalse(self.pid.exists())


if __name__=="__main__":
    unittest.main()


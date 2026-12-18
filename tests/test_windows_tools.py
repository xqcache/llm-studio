"""Offline tests for the GitHub tool installer. No real engines are executed."""
import hashlib
import io
import os
import tarfile
import importlib.util
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

spec = importlib.util.spec_from_file_location("windows_tools", Path(__file__).parents[1] / "scripts/windows-tools.py")
tools = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tools)


class ToolTest(unittest.TestCase):
    def test_studio_transport(self):
        with tempfile.TemporaryDirectory() as work, patch.object(tools, "STUDIO", True), \
                patch.object(tools, "emit") as emit, patch.object(tools, "fetch", side_effect=AssertionError):
            dest = Path(work) / "test.zip"
            partial = dest.with_name("payload.part")
            pkg = dict(url="https://github.com/test", name=dest.name, sha256=hashlib.sha256(b"data").hexdigest())
            with patch("builtins.input", return_value="dGVzdA=="):
                self.assertEqual(tools.page(pkg["url"]), "test")
            with patch("builtins.input", return_value="ok"):
                partial.write_bytes(b"wrong")
                with self.assertRaisesRegex(ValueError, "SHA-256"):
                    tools.download(pkg, dest)
                self.assertFalse(dest.exists())
                partial.write_bytes(b"data")
                tools.download(pkg, dest)
                self.assertEqual(dest.read_bytes(), b"data")
                emit.assert_called_with(github=pkg["url"], package=True)

    def test_rotate_and_recover(self):
        with tempfile.TemporaryDirectory() as work:
            home = Path(work).resolve()
            current = home / "engines/llama.cpp"
            previous = home / "run/backups/llama"
            def resolve(tool, variant, tag):
                return dict(tool=tool, version=tag, tag=tag, packages=[dict(name="test.zip")])
            def download(pkg, dest):
                with zipfile.ZipFile(dest, "w") as archive:
                    archive.writestr("llama-server.exe", b"test")
            with patch.object(tools, "resolve", resolve), patch.object(tools, "download", download):
                for tag in ("b1", "b2", "b3"):
                    tools.run(home, "install", "llama", "cpu", tag)
                self.assertEqual(tools.validate(current, "llama")["tag"], "b3")
                self.assertEqual(tools.validate(previous, "llama")["tag"], "b2")
                tools.run(home, "rollback", "llama", "cpu", "-")
                self.assertEqual(tools.validate(current, "llama")["tag"], "b2")
                self.assertEqual(tools.validate(previous, "llama")["tag"], "b3")
                rename = Path.rename
                def fail_stage(src, dst):
                    if src.name == "candidate":
                        raise PermissionError("locked")
                    return rename(src, dst)
                with patch.object(Path, "rename", fail_stage), self.assertRaises(PermissionError):
                    tools.run(home, "install", "llama", "cpu", "b4")
                self.assertEqual(tools.validate(current, "llama")["tag"], "b2")
                self.assertEqual(tools.validate(previous, "llama")["tag"], "b3")
                self.assertFalse(list((home / "cache/downloads").iterdir()))
                (current / "studio-release.json").unlink()
                with self.assertRaises(ValueError):
                    tools.run(home, "install", "llama", "cpu", "b4")
                self.assertTrue((current / "llama-server.exe").is_file())

    def test_archive_progress(self):
        with tempfile.TemporaryDirectory() as work:
            home = Path(work).resolve()
            data = os.urandom(5 * 1024**2)
            for extension in ("zip", "tar.gz"):
                source = home / ("engine." + extension)
                dest = home / extension
                if extension == "zip":
                    with zipfile.ZipFile(source, "w") as archive:
                        archive.writestr("worker", data)
                else:
                    with tarfile.open(source, "w:gz") as archive:
                        entry = tarfile.TarInfo("worker")
                        entry.size = len(data)
                        archive.addfile(entry, io.BytesIO(data))
                with patch.object(tools, "emit") as emit:
                    tools.unpack(source, dest)
                frames = [call.kwargs for call in emit.call_args_list]
                done = [frame["done"] for frame in frames]
                self.assertGreater(len(done), 2)
                self.assertEqual(done, sorted(done))
                self.assertEqual(done[0], 0)
                self.assertEqual(done[-1], frames[-1]["total"])
                self.assertEqual((dest / "worker").read_bytes(), data)

    def test_cancel_before_switch(self):
        with tempfile.TemporaryDirectory() as work:
            home = Path(work).resolve()
            scratch = home / "cache/downloads/strata-work"
            (scratch / "commit").mkdir(parents=True)
            with patch.object(tools, "switch") as switch, self.assertRaises(FileExistsError):
                tools.run(home, "rollback", "strata", "cuda13", "-", scratch)
            switch.assert_not_called()

    def test_hash_and_paths(self):
        with tempfile.TemporaryDirectory() as work:
            home = Path(work).resolve()
            archive = home / "bad.zip"
            with zipfile.ZipFile(archive, "w") as z:
                z.writestr("../escape.exe", b"invalid")
            with self.assertRaises(ValueError):
                tools.unpack(archive, home / "stage")
            self.assertFalse((home / "escape.exe").exists())
            src = archive.open("rb")
            src.headers = {}
            with patch.object(tools, "fetch", return_value=src), self.assertRaisesRegex(ValueError, "SHA-256"):
                tools.download(dict(name="bad.zip", url="", sha256=hashlib.sha256(b"").hexdigest()), home / "part")


if __name__ == "__main__":
    unittest.main()

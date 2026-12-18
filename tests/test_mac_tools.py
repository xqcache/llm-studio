"""Offline tests. Never launch a real model or use the installed tools."""
import hashlib
import importlib.util
import io
import json
import socket
import tarfile
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch


def module(name):
    file = Path(__file__).resolve().parents[1] / "scripts" / (name + ".py")
    spec = importlib.util.spec_from_file_location(name, file)
    tool = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(tool)
    return tool


installer = module("update-tool")
llama = module("mac-llama")


class MacTools(unittest.TestCase):
    def test_port_reuse(self):
        with socket.socket() as server:
            server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            server.bind(("127.0.0.1", 0))
            server.listen()
            addr = server.getsockname()
            with self.assertRaisesRegex(RuntimeError, f"{addr[1]} 已被占用"):
                llama.check_port(addr[1])
            with socket.create_connection(addr, timeout=2) as client:
                conn, _ = server.accept()
                conn.close()
                self.assertEqual(client.recv(1), b"")
        # The server closed first. Its accepted connection can still be in TIME_WAIT.
        llama.check_port(addr[1])

    def test_arguments(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            model = {"files": []}
            for role in ["weight", "vision"]:
                (root / role).write_bytes(b"x")
                model["files"].append(dict(path=role, size=1, role=role))
            cfg = dict(modelId="local/test", port=9931, maxContext="128K", gpuLayers="auto",
                       flash="auto", batch="512", kvType="f16", threads="auto", vision=True)
            args = llama.command(model, cfg, root)
            self.assertIn("--metrics", args)
            self.assertIn("--mmproj", args)
            self.assertIn("131072", args)
            self.assertNotIn("--image-min-tokens", args)
            ocr = dict(model, family="Xiaomi-OCR-0")
            args = llama.command(ocr, dict(cfg, maxContext="8K"), root)
            self.assertIn("8192", args)
            self.assertEqual(args[args.index("--image-min-tokens") + 1], "1024")
            with self.assertRaises(ValueError):
                llama.command(ocr, dict(cfg, vision=False), root)
            (root / "vision").unlink()
            with self.assertRaises(ValueError):
                llama.command(model, cfg, root)
            cfg["vision"] = False
            self.assertIn("--no-mmproj", llama.command(model, cfg, root))

    def test_splash_layout(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "run").mkdir()
            archive = root / "tool.tar.gz"
            with tarfile.open(archive, "w:gz") as tar:
                for name in ("release.json", "engine/splash", "python/bin/python3",
                             "install/launcher.py", "server/server.py", "splash-control.py"):
                    item = tarfile.TarInfo("build/" + name)
                    payload = b'{"version":"1"}' if name == "release.json" else b"stub"
                    item.size = len(payload)
                    tar.addfile(item, io.BytesIO(payload))
            with patch.object(installer, "BASE", root), patch.object(installer.sys, "stdin", io.StringIO("controller")), patch.object(installer.subprocess, "run"):
                installer.update("splash", archive, "1", hashlib.sha256(archive.read_bytes()).hexdigest())
            self.assertEqual((root / "engines/splash/splash-control.py").read_text(), "controller")
            self.assertFalse((root / "splash").exists())

    def test_transactions(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "run").mkdir()
            archive = root / "tool.tar.gz"
            binary = root / "engines/llama.cpp/llama-server"

            def exchange(a, b):
                temp = root / "swapping"
                a.rename(temp)
                b.rename(a)
                temp.rename(b)

            def install(version, corrupt=False):
                payload = version.encode()
                with tarfile.open(archive, "w:gz") as tar:
                    item = tarfile.TarInfo("build/llama-server")
                    item.size = len(payload)
                    tar.addfile(item, io.BytesIO(payload))
                sha = hashlib.sha256(archive.read_bytes()).hexdigest()
                installer.update("llama", archive, version, "" if corrupt else sha)

            with patch.object(installer, "BASE", root), patch.object(installer, "exchange", exchange), \
                    patch.object(installer.subprocess, "run") as check:
                install("b1")
                with self.assertRaises(ValueError):
                    install("b2", True)
                self.assertEqual(binary.read_bytes(), b"b1")
                install("b2")
                self.assertEqual(binary.read_bytes(), b"b2")
                installer.update("llama", "", "rollback", "")
                self.assertEqual(binary.read_bytes(), b"b1")
                check.side_effect = RuntimeError("invalid binary")
                with self.assertRaises(RuntimeError):
                    install("b3")
                self.assertEqual(binary.read_bytes(), b"b1")
                (root / "run/llama.pid").touch()
                with self.assertRaises(RuntimeError):
                    install("b4")


if __name__ == "__main__":
    unittest.main()

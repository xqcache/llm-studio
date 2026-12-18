"""Windows x64 GitHub release installer. Only runs on an explicit Studio action."""
import base64
import hashlib
import json
from pathlib import Path
import re
import shutil
import sys
import tarfile
import tempfile
import urllib.request
import zipfile

REPOS = {"atomic": "AtomicBot-ai/atomic-engine", "strata": "Niko1221/Strata", "llama": "ggml-org/llama.cpp"}
DIRS = {"atomic": "atomic-engine", "strata": "strata", "llama": "llama.cpp"}
WORKERS = {"atomic": "strata-poly.exe", "strata": "strata.exe", "llama": "llama-server.exe"}
R5 = "atomic-v0.1.66-r5"
LIMIT = 4 * 1024**3
STUDIO = False


def emit(**data):
    print(json.dumps(data), flush=True)


def fetch(url):
    response = urllib.request.urlopen(url, timeout=60)
    if not response.url.startswith("https://"):
        response.close()
        raise ValueError("GitHub 重定向地址不安全")
    return response


def page(url):
    if STUDIO:
        emit(github=url)
        return base64.b64decode(input(), validate=True).decode("utf-8")
    with fetch(url) as response:
        return response.read(8 * 1024**2).decode("utf-8")


def assets(base, tag):
    # GitHub's release fragment includes a digest per asset even when its REST API is rate limited.
    prefix = base.removeprefix("https://github.com") + "/download/" + tag + "/"
    for row in page(base + "/expanded_assets/" + tag).split("</li>"):
        name = re.search('href="' + re.escape(prefix) + r'([A-Za-z0-9._-]+)"', row)
        sha = re.search(r'>sha256:([a-f0-9]{64})<', row)
        if name and sha:
            yield name[1], sha[1]


def resolve(tool, variant, requested=""):
    base = f"https://github.com/{REPOS[tool]}/releases"
    tag_pattern = {"atomic": r"atomic-v\d+\.\d+\.\d+-r\d+", "strata": r"v\d+\.\d+\.\d+", "llama": r"b\d+"}[tool]
    if tool == "atomic" and variant == "r5":
        requested = R5
    tags = [requested] if requested else re.findall(r'expanded_assets/([^"?]+)', page(base))
    for tag in tags[:10]:
        if not re.fullmatch(tag_pattern, tag):
            continue
        found = dict(assets(base, tag))
        if tool == "atomic":
            version = tag.split("-")[1][1:]
            names = [f"atomic-engine-{version}-windows-x86_64-cuda13.zip"]
        elif tool == "strata":
            worker = next((n for n in found if re.fullmatch(
                r"strata-q4-lite-[0-9.]+-windows-x86_64-cuda-cuda13\.tar\.gz", n)), None)
            control = next((n for n in found if re.fullmatch(r"strata-control-[0-9.]+-windows-x86_64\.zip", n)), None)
            names = [worker, control]
        elif variant == "cpu":
            names = [f"llama-{tag}-bin-win-cpu-x64.zip"]
        else:
            names = [f"llama-{tag}-bin-win-cuda-12.4-x64.zip", "cudart-llama-bin-win-cuda-12.4-x64.zip"]
        if all(n in found for n in names):
            packages = [dict(name=n, sha256=found[n], url=f"{base}/download/{tag}/{n}") for n in names]
            if tool == "atomic":
                # Atomic publishes a native worker without HTTP. Pin the Control bridge separately.
                control = "strata-control-0.1.80-windows-x86_64.zip"
                packages.append(dict(name=control, sha256="4fc1cac2b13fc1d9d7691c318e629ff433e6815c7b40ea1c6b56d4cf40681374",
                                     url=f"https://github.com/{REPOS['strata']}/releases/download/v0.2.31/{control}"))
            version = tag.removeprefix("atomic-v") + (f" {variant}" if tool == "llama" else "")
            return dict(tool=tool, tag=tag, version=version, packages=packages)
    raise ValueError("未找到带 SHA-256 的 Windows x64 匹配包，请查看 GitHub 发布说明")


def download(pkg, dest):
    hasher = hashlib.sha256()
    if STUDIO:
        emit(github=pkg["url"], package=True)
        if input() != "ok":
            raise ValueError("下载中断")
        partial = dest.with_name("payload.part")
        with partial.open("rb") as file:
            while chunk := file.read(1024**2):
                hasher.update(chunk)
        if hasher.hexdigest() != pkg["sha256"]:
            raise ValueError("SHA-256 校验失败，未安装 " + pkg["name"])
        partial.rename(dest)
        return
    with fetch(pkg["url"]) as response, dest.open("xb") as file:
        total = int(response.headers.get("Content-Length", 0))
        while chunk := response.read(1024**2):
            if file.tell() + len(chunk) > LIMIT:
                raise ValueError("安装包超出大小限制")
            file.write(chunk)
            hasher.update(chunk)
            emit(status="下载 " + pkg["name"], done=file.tell(), total=total)
    if hasher.hexdigest() != pkg["sha256"]:
        raise ValueError("SHA-256 校验失败，未安装 " + pkg["name"])


def unpack(archive, target):
    label = "正在解压 " + archive.name
    remaining = 2 * LIMIT
    last = 0
    written = 0

    def save(name, size, source):
        nonlocal remaining, written, last
        dest = target / name
        remaining -= size
        if remaining < 0 or ":" in name or ".." in dest.parts or not dest.resolve().is_relative_to(target.resolve()):
            raise ValueError("安装包路径或大小异常")
        dest.parent.mkdir(parents=True, exist_ok=True)
        with source, dest.open("xb") as out:
            while chunk := source.read(1024**2):
                out.write(chunk)
                written += len(chunk)
                done = min(progress(), total - 1)
                if done - last >= 2 * 1024**2:
                    emit(status=label, done=done, total=total)
                    last = done
            if out.tell() != size:
                raise ValueError("解压长度不符 " + name)

    if archive.suffix == ".zip":
        with zipfile.ZipFile(archive) as z:
            total = max(1, sum(m.file_size for m in z.infolist()))
            progress = lambda: written
            emit(status=label, done=0, total=total)
            for member in z.infolist():
                if not member.is_dir():
                    save(member.filename, member.file_size, z.open(member))
    else:
        # Local archives are seekable. Report compressed bytes to avoid a second decompression pass.
        total = archive.stat().st_size
        emit(status=label, done=0, total=total)
        with archive.open("rb") as raw, tarfile.open(fileobj=raw, mode="r:gz") as tar:
            progress = raw.tell
            for member in tar:
                if member.isfile():
                    save(member.name, member.size, tar.extractfile(member))
                elif not member.isdir():
                    raise ValueError("安装包包含不支持的链接")
    emit(status=label, done=total, total=total)


def validate(directory, tool):
    marker = directory / "studio-release.json"
    if directory.is_symlink() or directory.resolve() != directory.absolute() or not marker.is_file():
        raise ValueError(f"目录不属于 LLM Studio，已保留 {directory}")
    meta = json.loads(marker.read_text("utf-8"))
    if meta["tool"] != tool or not (directory / WORKERS[tool]).is_file():
        raise ValueError("工具目录不完整，已停止切换")
    return meta


def switch(home, tool, stage, scratch):
    current = home / "engines" / DIRS[tool]
    backup = home / "run/backups" / tool
    prior = scratch / "prior"
    meta = validate(stage, tool)
    if current.exists():
        validate(current, tool)
    if backup.exists():
        validate(backup, tool)
    if stage != backup and current.exists() and backup.exists():
        backup.rename(prior)
    saved = scratch / "current"
    try:
        if current.exists():
            current.rename(saved)
        stage.rename(current)
        if saved.exists():
            saved.rename(backup)
    except OSError:
        if current.exists() and not stage.exists():
            current.rename(stage)
        if saved.exists():
            saved.rename(current)
        if prior.exists():
            prior.rename(backup)
        raise
    if prior.exists():
        shutil.rmtree(prior)
    return meta


def run(home, action, tool, variant, tag, workspace=None):
    if action == "check":
        return resolve(tool, variant)
    for rel in ("engines", "run/backups", "cache/downloads"):
        folder = home / rel
        folder.mkdir(parents=True, exist_ok=True)
        if folder.resolve() != folder:
            raise ValueError("工具目录不能指向工作区外部")
    if workspace is not None:
        if workspace.resolve() != workspace or workspace.parent != home / "cache/downloads":
            raise ValueError("工具暂存目录无效")
        scratch = workspace
    else:
        scratch = Path(tempfile.mkdtemp(dir=home / "cache/downloads", prefix=tool + "-"))
    try:
        if action == "rollback":
            stage = home / "run/backups" / tool
        else:
            meta = resolve(tool, variant, tag)
            if meta["tag"] != tag:
                raise ValueError("版本已变更，请重新检查")
            stage = scratch / "candidate"
            stage.mkdir()
            for pkg in meta["packages"]:
                archive = scratch / pkg["name"]
                download(pkg, archive)
                unpack(archive, stage / "control" if pkg["name"].startswith("strata-control-") else stage)
                archive.unlink()
            if not (stage / WORKERS[tool]).exists():
                workers = list(stage.rglob(WORKERS[tool]))
                if len(workers) != 1:
                    raise ValueError("未找到唯一的引擎程序")
                for item in workers[0].parent.iterdir():
                    item.rename(stage / item.name)
            (stage / "studio-release.json").write_text(json.dumps(meta, indent=2), encoding="utf-8")
        if workspace is not None:
            # Exactly one of Studio (cancel) and this helper (publish) can create this directory.
            (scratch / "commit").mkdir()
        emit(status="正在切换工具版本…")
        return switch(home, tool, stage, scratch)
    finally:
        # Do not discard either original if Windows refused a rename during recovery.
        if workspace is None and not (scratch / "current").exists() and not (scratch / "prior").exists():
            shutil.rmtree(scratch)


if __name__ == "__main__":
    try:
        action, tool, variant, tag, proxy, *paths = sys.argv[1:]
        STUDIO = proxy == "studio"
        if STUDIO or proxy == "direct":
            urllib.request.install_opener(urllib.request.build_opener(urllib.request.ProxyHandler({})))
        elif action != "rollback":
            proxies = urllib.request.getproxies()
            endpoint = proxies.get("https") or proxies.get("http")
            if not endpoint:
                raise ValueError("未检测到系统代理，请设置代理或关闭代理开关")
            urllib.request.install_opener(urllib.request.build_opener(urllib.request.ProxyHandler({"https": endpoint})))
        emit(result=run(Path.cwd().resolve(), action, tool, variant, tag, Path(paths[0]) if paths else None))
    except Exception as exc:
        emit(error=str(exc))
        sys.exit(1)

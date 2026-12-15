"""Offline Qwen4 GGUF preparation using the Control bundled with the selected Strata."""
import json
from pathlib import Path
import subprocess
import sys


def serve(first, second, folder, config_path, kv, reserve, *command):
    # The supervisor runs this from control/ in a Windows job, including the packer and server.
    sys.path.insert(0, str(Path.cwd()))
    import setup
    from strata_control import qwen4_family as family

    config = Path(config_path)
    cfg = json.loads(config.read_text(encoding="utf-8"))
    cache = Path(folder)
    cache.mkdir(parents=True, exist_ok=True)
    pack = cache / "pack"
    pending = cache / ".preparing"
    if pending.exists():
        # Control can mistake an interrupted, unstamped trunk for a legacy complete file.
        (cache / family.gguf_trunk_view()).unlink(missing_ok=True)
    pending.touch()
    print("正在检查 Strata 本地缓存，首次启动需要准备 GGUF 和分词器")
    trunk = setup.qwen4_gguf_prepare(cache, Path(first), pack)
    pending.unlink()
    profile = cache / family.GGUF_PROFILE_FILE
    if not profile.is_file():
        family.write_uniform_profile(profile)
    cards = setup.gpus()
    context = cfg.pop("context")
    args = family.gguf_engine_args(
        trunk, second, pack=pack, profile=profile, vision=cfg.get("vision"),
        ctx=context, kv=kv, backend="cuda",
        vram_gb=cards[0]["vram_gb"] if cards else None, ram_gb=setup.ram_gb())
    scaling, factor = setup.resolve_rope(context, None, None)
    if scaling:
        args.extend(["--rope-scaling", scaling, "--rope-scale", str(factor)])
    if args[args.index("--kv") + 1] != kv:
        raise ValueError("当前 Strata 不支持所选 KV 精度 " + kv)
    args[args.index("--vram-reserve-mib") + 1] = reserve
    cfg.update(args=args, arch=family.ARCH, tokenizer=str(pack / "tokenizer"), drafting="off")
    if "vision" in cfg:
        cfg["vision"]["model"] = str(trunk)
    config.write_text(json.dumps(cfg, ensure_ascii=False, indent=2), encoding="utf-8")
    print("正在启动 Strata Control", cfg["model_name"])
    return subprocess.call([sys.executable, "-B", "-X", "utf8", *command])


if __name__ == "__main__":
    sys.exit(serve(*sys.argv[1:]))

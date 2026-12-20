"""Resident MLX adapter. All weights are resolved locally by Studio."""
import json
import sys

sys.path.insert(0, sys.argv[1])
from mflux.models.common.config import ModelConfig


def load(job):
    if job["model"]["kind"] == "turbo":
        from mflux.models.z_image import ZImage
        model, config = ZImage, ModelConfig.z_image_turbo()
    else:
        from mflux.models.qwen.variants.txt2img.qwen_image import QwenImage
        model, config = QwenImage, ModelConfig.qwen_image()
    options = dict(model_config=config, model_path=job["path"])
    if job["lora"]:
        options.update(lora_paths=[job["lora"]], lora_scales=[job["scale"]])
    return model(**options)


pipeline = None
for line in sys.stdin:
    job = json.loads(line)
    if pipeline is None:
        pipeline = load(job)
    args = {key: job[key] for key in ("prompt", "width", "height", "seed")}
    args["num_inference_steps"] = job["steps"]
    if job["model"]["kind"] != "turbo":
        args.update(guidance=job["cfg"], negative_prompt=job.get("negative", ""))
    if job["init"]:
        args.update(image_path=job["init"], image_strength=job["strength"])
    pipeline.generate_image(**args).save(job["out"])
    print("\nSTUDIO_RESULT", flush=True)

"""Register the verified initial import. Never overwrite existing studio configuration."""
from pathlib import Path
import json

home = Path(__file__).resolve().parents[2]
settings = dict(defaultEngine="splash", active="qwen4-sc117", models=str(home/"models"), cache=str(home/"cache/kv"),
                modelRepositoryProxy=False, inferenceToolProxy=True, reduceMotion=False)
checks = json.loads((home/"cache/metadata/import.json").read_text())
repo = "SC117/Qwen4-35B-A3B-abliterated-UD-GGUF"
files = [dict(path=p,role="vision" if "mmproj" in p else "weight",**v)
         for p,v in sorted(checks.items()) if p.startswith(repo+"/")]
assert len(files)==3 and all((home/"models"/p).stat().st_size==v["size"] for p,v in checks.items())
model = dict(id=settings["active"],repo=repo,family="Qwen4-35B-A3B",quant="UD-Q4_K_M",
             alias="local/qwen4-uncensored",draft="_shared/DFlash2/Qwen4-35B-A3B",
             files=files)
profile = dict(engine="splash",maxContext="512K",maxMemory="27G",expertMemory="auto",pleMemory="auto",
               kvFormat="nvfp4",sparseKvMemory="768M",persistentCache=True,idleRelease="30m",
               maxConcurrentRequests=1,verifyRows="auto",vision=True,host="127.0.0.1",port=8000,offline=True)
for key,data in [("settings",settings),("models",dict(models=[model])),("profiles/qwen4-sc117",profile)]:
    with (home/"config"/(key+".json")).open("x") as f:
        json.dump(data,f,ensure_ascii=False,indent=2)
        f.write("\n")


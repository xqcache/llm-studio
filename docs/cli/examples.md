# 使用示例

## 在本机验证

```sh
modelisle doctor --json
modelisle doctor --fix
modelisle engine list
modelisle list
modelisle run /path/to/model.gguf --offline "给出一句问候"
```

替换文件路径，并确认已安装 llama-server。要隔离现有数据，可在运行前设置 `MODELISLE_HOME` 指向单独的工作目录。

## 先查看文件再下载

```sh
modelisle versions owner/repository --direct
modelisle pull owner/repository --quant Q4_K_M --dry-run --direct
```

将占位仓库替换为实际名称。如果同一量化有多个版本，使用 `versions` 返回的 `--id` 选择。确认后移除 `--dry-run`，在终端按提示操作。加 `-d` 可在后台下载。查看 `modelisle downloads` 获取任务 ID。新目录默认使用系统代理。模型直连可加 `--direct`，工具检查可用 `modelisle engine check llama --proxy http://127.0.0.1:7890`。

## 复用实例

```sh
modelisle serve MODEL_ID -d
modelisle ps --json
git diff | modelisle run MODEL_ID --offline "总结变更"
modelisle gateway start
curl --noproxy '*' http://127.0.0.1:11435/v1/models
modelisle gateway stop
modelisle stop INSTANCE_ID
```

MODEL_ID 来自 `modelisle list`，INSTANCE_ID 来自 `modelisle ps`。请等待实例进入 ready 状态。使用相同模型和上下文时会复用已有实例。只用 `run` 创建的实例默认空闲五分钟后停止。

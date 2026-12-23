# 工作空间与下载设置

桌面端、`modelisle` 和 `modelisled` 在启动时依次检查 `MODELISLE_HOME`、旧变量 `LLM_STUDIO_HOME`、偏好设置保存的目录，再使用默认的 `~/LLM`。Windows 还会识别应用上级已有的便携目录。指定独立工作目录的绝对路径，避免使用文件系统根目录或用户主目录。

macOS 和 Linux

```sh
export MODELISLE_HOME="$HOME/ModelIsleData"
modelisle doctor --json
modelisle doctor --fix
```

Windows PowerShell

```powershell
$env:MODELISLE_HOME = 'D:\ModelIsleData'
modelisle doctor --json
modelisle doctor --fix
```

`doctor` 只检查，`--fix` 创建缺失的子目录。模型和组件在 `models/`，推理工具在 `engines/`，受管理的 Python 等运行依赖在 `runtimes/`。配置、缓存、运行文件与 SQLite 历史分别在 `config/`、`cache/`、`run/` 和 `data/`。更改变量不会复制文件。外置目录不可用时，CLI 停止并提示重新连接或指定新的目录。

终端里的变量只影响从该环境启动的进程。macOS 从 Finder 启动时可改用偏好设置选择同一目录，或退出后在设置过变量的终端执行 `/Applications/ModelIsle.app/Contents/MacOS/ModelIsle`。后台实例不会随变量变化自动迁移。

## 单次下载

新工作空间默认使用系统代理。模型下载沿用已明确保存的 `models.proxy=false` 直连偏好。工具安装单独遵循系统设置。下载参数只覆盖本次任务，不修改默认值。

- `--direct` 直连，`--proxy system` 回到系统默认。
- `--proxy http://127.0.0.1:7890` 或 `--proxy socks5://127.0.0.1:1080` 指定代理，不支持嵌入用户名密码。
- `run` 用 `--proxy` 控制模型，用 `--tool-proxy` 单独控制自动安装的工具。工具管理命令直接用 `--proxy`。
- 本机推理请求直连。离线运行使用 `--offline`。不要将访问密钥写入配置或代理 URL。

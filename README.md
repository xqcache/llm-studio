# LLM Studio

LLM Studio 是一款基于 Qt 6、QML 和 C++20 的本地推理管理器。你可以下载和校验 GGUF 模型，管理推理服务，在内置对话中发送文字和图片，并查看速度、用量和电费。

| 平台 | 推理工具 |
| --- | --- |
| macOS（Apple Silicon） | Splash、llama.cpp |
| Windows x64 | Atomic Engine、Strata、llama.cpp |

[下载模型](#download-models) · [工作目录](#llm-工作目录) · [Windows](#windows-使用) · [macOS](#macos-日常使用) · [开发与验证](#开发与验证)

## 界面速览

**运行总览**集中了服务启停、模型选择和快捷参数。左侧曲线可切换生成速度与预填充速度，下方显示内存、上下文和缓存占用。

![运行总览中的速度曲线、资源使用和常用参数](docs/screenshots/overview.png)

以下截图均由应用在独立测试目录中使用演示数据渲染。点击图片可查看大图，图中的性能和能耗数值仅用于说明界面。

| 启动参数 | Token 用量 |
| --- | --- |
| ![Splash 的上下文、内存、KV 缓存和服务参数](docs/screenshots/parameters.png) | ![Token 用量按小时分布](docs/screenshots/tokens.png) |
| 只显示所选工具的参数，按模型保存。 | 点击总览中的用量卡片，查看输入、输出和缓存复用。 |

**能耗统计**分别展示整机和推理工具的估算电费。近七天图表可切换用电量与电费，支持统一电价和峰谷电价。

![整机与推理工具的分项用电量和电费](docs/screenshots/energy.png)

## 通用操作

启动时只检查服务。通过「推理工具」选择引擎，切换前先停止正在使用的服务。「启动参数」只显示当前选定工具的参数。运行总览与完整参数页共用当前模型的引擎草稿。多模态开关决定是否加载视觉投影，取决于模型文件及服务能力。图片请求成功并不能证明模型正确识图。

模型回答默认渲染 Markdown，支持标题、列表、表格和代码块。点击「查看原文」可选择并复制 Markdown 源码，历史记录保留原文。回答中的图片链接不会自动加载。

「对话」使用当前服务的 OpenAI 兼容接口，支持多轮、流式回答、思考内容、停止和清空。在消息框按回车发送，按 Shift + 回车换行。使用 macOS 的 ⌘V 或 Windows 的 Ctrl+V 可粘贴截图或复制的本地 PNG、JPEG 文件。发送前可预览、替换或移除图片。每次附一张，最大 16 MiB，剪贴板位图按 PNG 编码后计大小。回复上限和温度随每次请求发送。切换模型或引擎会离开当前对话，可从「本机对话历史」选择同一引擎和模型的旧对话继续。

<a id="download-models"></a>

## 查找和下载模型

1. 在「发现模型」输入模型名称，按回车搜索。已知完整的 `作者/仓库` 时，直接输入即可查看版本。搜索结果来自 HF Mirror。
2. 点击「选择版本」，按需要选择量化方式。列表显示权重大小和分片数，分片缺失或缺少 SHA-256 的版本不会列出。
3. 纯文本模型可以只下载权重。需要看图或识别文档时，按模型说明选择匹配的视觉投影（mmproj）。如果仓库提供多个投影，可在下拉框中选择具体文件。部分模型在 macOS 上还可选配 Splash 的 DFlash2 草稿模型。
4. 确认保存位置和文件大小，点击「开始下载」。下载完成后自动校验文件，在「本地模型」查看结果。下载不会停止正在运行的服务。

![选择 GGUF 权重、视觉投影和保存位置](docs/screenshots/download.png)

文件默认保存在工作目录的 `models/<作者>/<仓库>/` 下，保留上游文件名和相对子目录。不同量化版本可以共用校验一致的投影文件。

### 选择推理工具

可下载的 GGUF 不限于预先识别的模型家族。能否运行取决于引擎版本、模型架构、量化格式和硬件资源。先在「推理工具」安装兼容的引擎，再到「本地模型」选择模型，在「启动参数」核对上下文、内存及图片输入，最后从「运行总览」启动。

对于支持视觉的模型，可在「对话」中添加图片，输入识别、翻译或描述要求。文档识别可以尝试“按阅读顺序提取正文，保留原文和表格”。请用已知内容的图片核对结果。

## DFlash2 草稿模型

在 macOS 上使用 Splash 时，打开「本地模型」并选中已下载的主模型。Studio 会从 HF Mirror 获取 incoai 公开的 DFlash2 目录，在本机匹配目标模型。查询目录时不会上传本地模型清单，也不会自动下载权重。

| 主模型详情中的操作 | 点击后会发生什么 |
| --- | --- |
| 下载并关联 | 下载匹配的草稿权重和配置，校验通过后关联到所选主模型。 |
| 一键关联 | 校验并复用本地已有的相同版本，省去重复下载。 |
| 一键更新 | 取回最新版本，完成校验后切换所选主模型的关联。其他模型继续使用原版本。 |
| 检查更新 | 刷新上游版本信息，已是最新版时无需下载。 |

![DFlash2 组件页显示主模型、匹配版本、一键更新和引用关系（演示数据）](docs/screenshots/dflash2.png)

- **使用与停用**　运行中的主模型需要先手动停止才能更换组件。新关联默认启用，若此前已关闭，请在「启动参数」中开启「DFlash2 推测解码」。停用会保留文件和关联。
- **旧版组件**　缺少版本记录时，点击「一键更新」会先核对本地文件与上游校验值。内容一致时只补充版本记录。
- **回退与清理**　在「本地模型 → 模型组件 → 高级选项」中选择旧版本重新关联。组件存储在模型目录的 `_shared/DFlash2/` 下，解除全部引用后才可以移到废纸篓。
- **暂无匹配**　自动匹配要求目标标识明确、版本唯一，且组件仓库根目录提供 `model.safetensors` 和 `config.json`。缺少可靠依据时保留原有关联。仅在已确认兼容时使用高级选项手动选择。匹配结果基于上游声明，实际加速效果取决于主模型与推理环境。

llama.cpp 不加载这套组件，Windows 引擎的推测解码设置独立管理。

## LLM 工作目录

默认使用用户主目录下的 `LLM`。首次启动自动创建所需的数据目录。进入「偏好设置 → LLM 工作目录」选择文件夹或恢复默认。请先停止服务并完成下载、安装。

- **只切换** 在下次启动使用选中的文件夹，原数据保留。可以选已有工作目录。
- **同时迁移** 需要空文件夹。应用复制模型、推理工具、配置、缓存、历史数据库、日志和备份，校验文件及数据库后保存新路径。原目录内的模型和缓存路径随之更新，独立指定在目录外的文件保持原位。请预留足够空间。
- **迁移成功后** 再选择保留旧目录或把已迁移的原数据移到废纸篓。不会清理源码、应用和其他未迁移的文件。完成选择后应用退出，重新打开即使用新目录。外置盘不可用时会提示并临时使用默认目录。

工作目录选择独立保存在用户设置中。环境变量 `LLM_STUDIO_HOME` 优先级最高，指定后界面不再更改工作目录。Windows 未手动选择时仍会识别应用上级已有的旧工作目录。

## Windows 使用

运行发布包中的 `LLM Studio.exe`，默认打开「运行总览」。启动时只查询服务状态。左下角每 1.5 秒刷新 Windows 可用内存和 NVIDIA GPU 0 的空闲显存。NVML 不可用时显存显示为「—」。

- 「推理工具」右上角点击「安装推理工具」，选择工具和版本，核对 GitHub 发布包并确认安装。需要 PATH 中有 Python 3.10+。代理开关控制下载是否使用系统代理。安装到 `engines` 下，校验每个包的 SHA-256，保留上一版到 `run/backups/<工具 ID>`。可从卡片回退，不覆盖未由 Studio 安装的目录。服务运行期间仍可安装、更新或回退其他工具。更新或回退正在使用的工具前，请先停止该服务。
- [Atomic Engine](https://github.com/AtomicBot-ai/atomic-engine/releases) 可选 r5 或最新 Windows CUDA 13 版，同时下载 [Strata Control 0.1.80](https://github.com/Niko1221/Strata/releases/tag/v0.2.31) 作为 HTTP 桥接。[r5 对 Qwen4 的说明](https://github.com/AtomicBot-ai/atomic-engine/blob/atomic-v0.1.66-r5/README.md#L237) 标明只支持文本。保留图片配置时会阻止这条路径启动。要运行纯文本，请显式关闭该模型的「配置图片输入」。不自动更改上下文。
- [Strata](https://github.com/Niko1221/Strata/releases) 匹配同时包含 Qwen4 CUDA 13 引擎和 Windows Control 的版本。选择本地 Qwen4-35B-A3B 双分片 GGUF 后，点击「运行总览 → 启动服务」。默认监听 127.0.0.1:8094。首次启动用随包 Control 离线生成 `cache/strata/<模型 ID>`，占用空间取决于模型，后续启动可复用。第二分片和 mmproj 直接从原目录读取。
- [llama.cpp](https://github.com/ggml-org/llama.cpp/releases) 支持 CPU x64 和 CUDA 12.4（含 cudart）安装、更新和回退。可用本地 llama-server 启动。默认端口 9931，使用 /props 读取运行时上下文和视觉能力，再核对 /v1/models。
- 只在「推理工具」卡片点击「选择工具」切换当前工具。各工具独立保存配置，切换工具会提示确认丢弃未保存的参数。顶部的启动、停止和重启始终针对当前工具。Atomic 可设置显存预留、专家缓存、线程、预填充批量和推测解码。llama.cpp 可设置 GPU 卸载层数、KV 精度、Flash Attention、线程和批量。Strata 可设置显存预留和 KV 精度，超过 256K 时按 Control 的规则使用 YaRN 扩展。三者均可设置上下文要求、图片输入、回复上限和采样温度。温度选“引擎默认”时不发送 temperature。
- 启动时识别 `models/<作者>/<仓库>/<量化版本>/` 中的完整 GGUF 分片，也识别仓库根目录中的单文件和共享 mmproj。外部放入的未登记文件只读。已登记模型的文件哈希可用于「校验 SHA-256」和「检查更新」。登记模型升级时用同盘硬链接在 `run/backups/models/<模型 ID>/` 保存上一版文件和清单。备份失败时停止升级。不要原地改写硬链接文件。
- 已有服务的模型 ID、上下文和配置要求的图片能力都匹配时才会复用。停止只作用于本程序启动的实例。模型元数据和界面偏好在 `config/windows`，运行参数在 `run/studio-windows`，日志在 `run/logs`。工作目录选择见上文。

可选配置文件 `config/windows-inference.json` 的示例。路径相对于工作目录。三种本地工具默认用首个权重文件名去掉分片后缀并转为小写作为服务别名。多模型时，按 `config/windows/models.json` 的模型 ID 分项覆盖 `modelId` 和启动参数。外部 Strata 服务需在 `strata` 项写明实际 `modelId` 和 `apiBase`。密钥可用环境变量 `LLM_STUDIO_ATOMIC_API_KEY`、`LLM_STUDIO_LLAMA_API_KEY` 或 `LLM_STUDIO_STRATA_API_KEY` 配置。

```json
{
  "atomic": {
    "root": "engines/atomic-engine",
    "models": "models",
    "apiBase": "http://127.0.0.1:8092/v1",
    "healthPath": "/health",
    "context": 524288,
    "vision": true
  }
}
```

在 MSVC x64 Developer PowerShell 中构建，关闭已运行的窗口后再覆盖安装。设置 `LLM_STUDIO_CHECK_RELEASES=1` 可额外测试 GitHub 发布查询。

```powershell
# 在 llm-studio 源码目录的上一级执行
if (!$env:QT_ROOT) { $env:QT_ROOT = qtpaths6 --query QT_INSTALL_PREFIX }
$env:Path = "$env:QT_ROOT\bin;$env:Path"
cmake -S llm-studio -B build/llm-studio -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$env:QT_ROOT"
cmake --build build/llm-studio --clean-first
ctest --test-dir build/llm-studio --output-on-failure
python -I -B llm-studio/tests/test_windows_tools.py
cmake --install build/llm-studio --prefix "$PWD/bin/LLM Studio"
windeployqt --release --no-translations --qmldir llm-studio/qml 'bin/LLM Studio/LLM Studio.exe'
Copy-Item "$env:QT_ROOT/plugins/platforms/qoffscreen.dll" 'bin/LLM Studio/platforms/'
```

## macOS 日常使用

「安装推理工具」提供 Splash 和 llama.cpp 的 ARM64 安装包。GitHub API 限流时，Studio 自动从官方发布页读取文件清单和 SHA-256。若 llama.cpp 稳定版通过 `nightly-tag.txt` 指定构建，Studio 会先校验该文件，再查找对应的 ARM64 包。优先使用 Splash 自带 Python，否则使用 /usr/bin/python3，解压需支持 tarfile 的 data 过滤器。Splash 安装到工作目录的 `engines/splash/`，llama.cpp 安装到 `engines/llama.cpp/`。llama.cpp 使用 Metal，GPU 卸载层数为 0 时使用 CPU。默认端口 9931。配置保存在 config/profiles/llama/，原有 Splash 配置路径不变。只有由管理器登记的 llama.cpp 目录允许更新。

打开 `~/LLM/bin/LLM Studio.app`。应用启动时只读取现有服务状态，点击「启动服务」后才会加载模型。关闭窗口会保留已运行的推理服务，停止推理请使用「停止」。

- 「运行总览」的 Splash 常用参数保留 KV 热缓存，支持自动、384、512、768、1024 和 1536 MiB。未选择模型或模型不支持时显示原因并禁用选择器。
- 「运行总览」可以切换模型、设置常用参数，并查看生成速度、首字延迟、内存和缓存。服务未启动时指标留空。上下文占用由活动 KV 页估算。
- 「启动参数」按模型保存。更换运行中的模型会先确认，再停止原实例并加载新模型。「运行日志」可以过滤警告和错误。
- 「本地模型」支持搜索、校验、检查更新和移到废纸篓。正在使用的模型受保护，删除时会保留共享文件。检查更新对比上游文件与登记的哈希，检查磁盘内容请使用「校验 SHA-256」。
- 「发现模型」从 HF Mirror 搜索公开 GGUF 仓库，也可输入完整的 `作者/仓库`。下载前请按所选引擎的支持范围确认模型兼容性。
- 「下载管理」一次处理一个模型。暂停后可以继续。若应用中途退出，重新选择相同仓库和版本可复用部分文件。取消会删除该任务的临时下载。
- 「推理工具」从 GitHub Releases 检查 Splash 稳定版。先停止服务再更新。下载完成后校验 SHA-256 和启动参数，保留上一个版本。同一版本不提供回退操作。

## 速度与用量

llama.cpp 通过 --metrics 启用 Prometheus 指标。Atomic 和 Strata 使用 Control 的 /metrics。累计 Token 差值按采样时段写入 SQLite，支持界面关闭后受管服务继续统计。独立外部服务只统计连接期间观察到的增量，未提供请求数、缓存量或耗时的指标不能完整统计。

总览每 1.5 秒读取一次本机状态。「实时生成速度」使用相邻采样之间的输出增量与解码耗时增量。「本次平均」使用当前引擎累计的输出和解码耗时，空闲时间不会稀释均值。切换到预填充时会相应改用预填充计数。重启服务后按新服务的计数重新计算。

点击速度图下方的「今日 Token」「本周 Token」或「今年 Token」查看输入、输出、缓存命中和请求数。日视图按小时分组，周视图从周一开始，年视图从 1 月 1 日开始。可以前后翻阅，悬停在柱形图上查看明细。完整输入已包含缓存命中的部分，合计只加输入和输出。此处计算请求用量，不能直接换算成硬件实际执行的计算量。

Splash 适配器使用本机日志中的 Done 和 Cancelled 行，按请求结束时间计入已产生的 Token。未结束的请求会在结束后统计。读取现有日志和上一次轮换的日志，按文件身份和字节位置增量处理。界面关闭期间使用本目录的启动脚本也会在轮换前补计。早于留存日志且没有统计记录的请求无法恢复。日志没有日期，按文件修改日期和时间跨午夜的顺序推算，跨多个无日志日的历史数据可能有日期偏差。用量表只保存每小时的计数及日志读取进度。

图表时间范围、速度指标、日志级别和跟随滚动即时保存到 `config/interface.json`。搜索文字不保存。启动参数依然需要显式保存或应用，代理开关独立持久化。

## SSD 缓存管理

在「运行总览」的 SSD 缓存进度条旁打开「缓存管理」。运行中显示当前服务的缓存占用和实际配额、KV 与状态快照分项、磁盘可用空间及最近一小时、一天的写入量。Token 命中率按本次服务的输入计算，SSD 恢复量已计入总复用量。未收到请求时命中率留空。

「启动参数」中的 SSD 缓存容量和每日写入上限按模型保存，支持预设值和自定义整数 GiB。原有配置沿用自动容量和每日写入不限。自定义值传给 Splash 的 `--max-cache-disk` 和 `--max-cache-disk-writes`。持久化开关决定重启后是否保留缓存。减少容量或耗尽写入额度可能缩短可用上下文。

服务停止后，弹窗按当前持久化目录汇总所有模型的本地缓存。确认清理会永久删除其中可识别的 KV 与状态数据，保留锁文件。清理前会重新检查服务状态、目录内容和文件占用。遇到不完整的缓存组、链接、文件变化或无法核实占用时会停止操作。预计释放量按文件已分配空间计算，实际可用空间变化可能受 APFS 快照影响。

## 本机历史数据库

两个平台都使用工作目录的 data/studio.db。更改 LLM_STUDIO_HOME 会切换数据目录。Qt 需要 Sql 模块和 QSQLITE 驱动，Windows 发布包需包含 sqldrivers/qsqlite.dll，Splash 日志采集需要 Python sqlite3。配置、模型清单和空闲功率校准继续使用 JSON。

首次读取每个引擎时自动导入旧 run/usage 和 run/energy 统计文件，按文件提交并保留原件，重复启动不会重复累加。升级前请正常停止旧版服务，避免新旧采集器同时写入。独立启动脚本需要配套新版 Splash 控制器，应用内启动使用随应用打包的版本。

| 表 | 内容 |
| --- | --- |
| inference_sessions、energy_daily | 受管服务实例及每日能耗 |
| power_samples | 采集器写盘时的整机、推理估算及可用的 GPU 读数，缺失值为 NULL |
| token_usage、usage_state | 各引擎每小时输入、输出、缓存和请求数，累计计数器或日志读取位置 |
| performance_samples、cache_stats | 界面连接期间按引擎和模型记录速度、首 Token 延迟和可用缓存指标，间隔至少 5 秒 |
| chat_sessions、chat_messages | 本机对话列表及完成的问答文本，图片仅留占位，不保存附件路径、推理过程或未完成的回复 |

对话以明文保存在本机。「新对话」保留旧记录，「删除」确认后删除所选会话及消息。恢复后继续发送会包含历史文字，不会重发图片。历史不会自动过期。备份时请先退出应用并停止受管服务，或使用 SQLite 在线备份功能。运行中使用 WAL，单独复制主文件可能遗漏尚未合并的记录。

## 能耗统计

蓝色为整机功率，绿色为推理估算，两者不可相加。macOS 尝试读取 AppleSMC 的 PSTR，Windows 尝试读取明确标识为整机的 EMI 通道或电池放电功率。无整机读数时仅显示可用的 GPU 数据，并独立保存。传感器缺失时显示「—」。整机读数包含其他应用。应用打开时即采集，模型未启动也会计入整机历史。关闭界面后由仍在运行的受管服务接续采集。整机电费跨模型累计，推理工具电费按所选模型估算，两者不可相加。峰谷计费中带星号的金额只涵盖有分时记录的电量。

Windows 服务托管进程每两秒采样。CPU 采用 EMI 的 CPU 能耗与作业 CPU 时间占比估算，GPU 采用 NVIDIA GPU 0 的 NVML 板卡功率和推理活跃区间，其他负载和多卡配置会影响结果。无法读取的分项不补零。旧版记录仅用于推理统计。

在「运行总览」点击闪电图标或直接打开「能耗统计」。选择模型可查看本次或上次服务、今日、本周、本月、今年的累计用电和近七天的用电趋势。图表可在每日用电量和电费之间切换，电费按当前电价计算。周期卡片按整机电费、整机功耗、推理电费、推理功耗排列，功耗行显示累计用电量，悬停查看采样期间平均功率。蓝绿横条对比同一周期的整机和推理数据。电价按元/度填写并保存到 `config/interface.json`。默认按统一电价估算，未设置时只显示电量。工具栏显示已保存的计费方式、单价和峰谷模式下的当前时段。点击「电价设置」可修改统一单价，或选择「峰谷电价」并填写峰价、谷价和每日谷时段，时间按本机时钟以 15 分钟为单位选择，允许跨午夜，其他时间按峰价。初始谷时段示例为 22:00 至次日 08:00，请按当地电价调整。切换模式保留两套设置。分时电量随能耗记录写入 SQLite，按当前设置重算。无分时记录的电量不计入峰谷费用。1 度 = 1 kWh = 1000 Wh。

macOS 应用内的 `llm-energy` 随受管服务运行，无需管理员权限。它每两秒核对进程身份，读取 CPU 进程树能量计数、整机 GPU 能量计数和本机服务的推理状态。关闭界面后继续采样，仅降低写盘频率，服务结束后退出。记录按模型和服务实例存储，保存每日累计、最新状态和写盘时的有效功率读数。以前未采样的时段和休眠间隔无法补计。

- 推理工具功率优先按整机功率减去启动前 60 秒内服务关闭时的有效读数中位数估算，最低为零。基线在会话内固定，包含加载、待命和生成期间的增量，其他应用负载也会影响结果。CPU 和 GPU 只供参考。历史记录保留原值。
- 缺少启动前基线或整机读数时，回退到进程 CPU 加推理活跃区间的 GPU 估算。GPU 扣除近期空闲功率的第 20 百分位数，首次校准需要至少五个空闲样本。
- 每百万 Token 用电以采样期间的预填充和解码计数增量为分母。总览的请求用量使用日志，统计口径有所不同。累计值按本地自然日切分，周一为一周的开始。

## 网络与代理

| 开关 | 默认值 | 影响范围 |
| --- | --- | --- |
| 模型仓库代理 | 关闭 | 模型搜索、文件清单、检查更新、权重及配件下载 |
| 推理工具代理 | 开启 | 工具版本查询、校验文件、安装包下载 |

设置即时保存，下一次请求生效。进行中的模型下载可暂停再继续。每次联网按用途和目标 URL 查询 macOS 系统代理，支持 HTTP 和 SOCKS5。指定走代理却未检测到时会提示并停止该请求。管理器对本地服务的访问始终直连。通过浏览器打开发布说明时，使用浏览器自己的网络设置。

## 本机目录

以下以默认工作目录为例。源码、构建产物和应用由开发者自行放置，使用发布包无需准备源码。

Studio 安装的推理工具统一放在工作目录的 `engines/`，下载的模型及组件放在 `models/`。更换工作目录时两者随之切换。旧版 macOS 用户请先停服并退出应用，将原来的 `splash/`、`llama/` 分别移至 `engines/splash/`、`engines/llama.cpp/`，自定义模型目录中的文件按原相对路径移至 `models/`。请勿覆盖已有目录。

| 路径 | 内容 |
| --- | --- |
| `~/LLM/llm-studio` | 源码和 `docs/prototype` 中的原始设计稿 |
| `~/LLM/bin/LLM Studio.app` | 已打包的应用 |
| `~/LLM/engines/splash` | 引擎、自带 Python 和控制脚本 |
| `~/LLM/models/<作者>/<仓库>/` | 模型权重、分片和视觉投影 |
| `~/LLM/engines/llama.cpp` | macOS 和 Windows 的 llama.cpp |
| `~/LLM/engines/atomic-engine`、`~/LLM/engines/strata` | Windows 推理工具 |
| `~/LLM/models/_shared` | 多个量化版本可共用的草稿模型 |
| `~/LLM/config` | settings.json、models.json、profiles 和工具更新脚本 |
| `~/LLM/cache` | 持久化 KV、下载暂存和初次导入的哈希清单 |
| `~/LLM/run` | 进程身份记录、锁、日志、模型和工具备份 |
| `~/LLM/data/studio.db` | 本机统计和对话历史 |
| `~/LLM/run/energy` | 采集锁、旧版备份和本机 GPU 空闲校准记录 |
| `~/LLM/build` | 构建目录和应用打包中间文件 |

连接外部客户端时，复制「运行总览」显示的 API 地址，使用当前模型的服务别名。端口和别名以「启动参数」为准。

**隐私提示**　对话正文、用量、运行日志和服务配置保存在本机。提交问题时请隐藏个人路径、设备信息、密钥与对话内容。请勿将工作目录、数据库、模型文件或服务日志提交到源码仓库。

## 开发与验证

macOS 使用 CMake 3.25 及以上版本的工作流预设、Ninja、Apple Clang 和 Qt 6。优先使用 CMake 选定的 Qt（Qt6_DIR、Qt6_ROOT 或 CMAKE_PREFIX_PATH）。未指定时可设置 QT_ROOT 或将 qtpaths6 放入 PATH。打包使用选中 Qt 的部署工具和插件。只编译和打包可执行以下命令。

```sh
cd ~/LLM/llm-studio
cmake --workflow --preset macos-app
# 可选：将完整的签名应用安装到 ~/LLM/bin
cmake --install ../build/.cmake
```

产物位于 `~/LLM/build/release/LLM Studio.app`，包含 Qt 运行库、QML、SQLite 驱动和 llm-energy。工作流使用两个编译任务，完成本机临时签名和静态验签，不运行测试，不启动应用，也不替换 bin 中的版本。中间文件位于 `~/LLM/build/.cmake`，增量打包可用 `cmake --build ../build/.cmake --target macos_app`。

以下为包含测试和安装到 bin 的完整流程。构建脚本负责 GUI、Qt 运行库、签名和测试，保留现有引擎、模型和配置。可用 `QT_ROOT` 指定其他兼容的 Qt 安装目录。

```sh
cd ~/LLM/llm-studio
sh scripts/build.sh
python3 -B tests/test_mac_tools.py -v
python3 -B tests/test_controller.py -v
../build/.cmake/network_checks -v1
../splash/python/bin/python3 -B -s ../splash/splash-control.py check
```

构建包含分片解析、回环续传、哈希失败保护、代理开关联动和能耗归属、日历分摊和打包后十页离屏渲染。控制器测试只运行临时模拟服务。可选的网络测试使用独立配置访问真实公开元数据。最后一条命令只解析启动参数。

工具描述在 `src/engine/Registry.h`，常用参数与能力在 `qml/engines/`，网络策略以 `Source::Models` 与 `Source::Tools` 区分。Windows 的本机服务控制和 OpenAI 兼容 API 位于 `src/engine/LocalBackend.cpp` 与 `src/engine/LocalInference.cpp`。

源码中的 `scripts/register.py` 仅用于首次登记已核验的本机导入，不会覆盖已有配置。修改控制器或更新脚本后需要同步对应的运行副本。

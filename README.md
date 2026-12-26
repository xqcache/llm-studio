# ModelIsle

ModelIsle 原名 LLM Studio。升级后可继续使用原来的工作目录、模型和历史记录。

在 macOS 和 Windows 上下载、运行和管理本地语言模型与生图模型。在同一个工作台里对话、识别文档和生成图片，或通过兼容 OpenAI 的 API 接入其他应用。

**[下载便携版](https://github.com/xqcache/modelisle/releases/latest)** · [TUI 运行截图](#tui-交互式终端) · [使用指南](docs/usage.md) · [编译与部署](#build) · [致谢](#credits)

## 界面语言 / Language

桌面端打开 **偏好设置 → 界面语言**，可选跟随系统、简体中文或 English。TUI 按 **8** 进入设置，选中 **界面语言** 后按 **Enter** 切换。当前界面立即生效，同一工作区的其他客户端下次启动时使用新设置。

Open **Preferences → Language** or press **8** in the TUI, select **Language** and press **Enter**. To switch from Chinese, choose **English** in **偏好设置** or run `modelisle config set language en-US`. Use `zh-CN` for Simplified Chinese or `auto` to follow the system. The default is English on non-Chinese systems.

## TUI 交互式终端

运行 `modelisle tui`，可直接在终端查看生成速度和功耗、启停模型、选择量化版本、管理下载和继续对话。按 `0` 到 `8` 切换页面，按 `?` 查看快捷键。操作前按 `Enter` 确认，按 `Esc` 取消。

[![TUI 运行总览，左侧为生成速度和整机功率，右侧为设备资源和运行任务，底部为当前服务](docs/screenshots/tui/overview.png)](docs/screenshots/tui/overview.png)

| **本地模型 · 查看运行状态和内存预算** | **发现模型 · 对比量化版本和下载大小** |
| --- | --- |
| [![模型列表和已运行实例的端口、量化及上下文](docs/screenshots/tui/models.png)](docs/screenshots/tui/models.png) | [![按关键词搜索模型，查看 AI 匹配建议和下载计划](docs/screenshots/tui/variants.png)](docs/screenshots/tui/variants.png) |
| **下载队列 · 查看网速、进度和剩余时间** | **80 列终端 · 窄屏下的运行总览** |
| [![三个并行下载任务和一个已暂停任务](docs/screenshots/tui/downloads.png)](docs/screenshots/tui/downloads.png) | [![80 列终端内纵向排列的速度与功率图表](docs/screenshots/tui/narrow.png)](docs/screenshots/tui/narrow.png) |

点击图片可查看原图。以上画面由 macOS 上 ModelIsle 0.3.0 的实际终端输出渲染，模型、仓库、任务和推理数据为模拟示例。

### 启动 TUI

- macOS 安装到「应用程序」后，运行 `/Applications/ModelIsle.app/Contents/Helpers/modelisle tui`。
- Windows 在解压目录打开 PowerShell，运行 `.\bin\modelisle.exe tui`。
- Linux 可按 [CLI 手册](docs/cli/commands.md#从源码构建) 独立编译。
- 远程主机已将 `modelisle` 加入 PATH 时，运行 `ssh -t HOST modelisle tui`。建议使用 UTF-8 终端和等宽字体。

在模型页按 `S` 启动模型。模型已运行时，按 `Enter` 查看对应实例，按 `X` 停止。退出面板用 `Q`，常驻实例和下载任务会继续运行。[查看全部按键](docs/cli/commands.md#交互式终端面板)

## 命令行与后台服务

[CLI 手册](docs/cli/commands.md) · [本机调用示例](docs/cli/examples.md) · [开发路线](docs/development/roadmap.md)

0.3.0 起，便携版包含命令行客户端 `modelisle` 和后台服务 `modelisled`。

在「本地模型」选中语言模型，打开「更新与组件」，可以检查当前模型的权重、视觉投影，并按推理工具搜索和关联不同来源的 DFlash2。TUI 模型页按 `D`，命令行使用 [`modelisle draft search`](docs/cli/commands.md#批量检查与-dflash2)。

同一工作目录下，桌面和命令行共享语言模型服务与下载队列。用「运行总览」右上角的「启动服务」启动本地 llama.cpp 或 macOS 上的 Splash 后，可用 `modelisle ps` 查看实例、端口和用量。也可以从命令行启动，在桌面继续对话、查看日志或停止指定实例。关闭窗口后，常驻实例和后台下载会继续运行。需要登录时自动启动后台程序，可在「偏好设置」中开启，默认关闭。

用 `modelisle image list` 查看本地生图配置，运行 `modelisle image generate "雨后的山间小路" -d` 提交任务。桌面与终端共用生成队列和图片库。已有视觉实例时，用 `modelisle ocr page.png --output page.md` 识别文档，结果不会写入聊天历史。[更多示例](docs/cli/commands.md#图片生成与文档识别)

## 桌面功能与运行截图

![运行总览显示模型选择、服务启停、实时速度曲线、内存占用和快捷参数](docs/screenshots/studio/overview.png)

- **模型与推理工具**　按作者、参数规模和模型标注筛选。用「AI 匹配」根据本机硬件推荐量化版本、推理工具与上下文。支持并行下载、断点续传、文件校验和工具版本回退。
- **运行总览**　切换模型、启停服务，调整上下文长度等常用参数。查看首字延迟、生成速度、Token 用量和运行日志。
- **图片生成**　选择权重时检查文本编码器、VAE 等依赖，复用已有组件。工作台支持文生图、图生图、粘贴参考图及从 macOS「照片」导入。可查看逐张分辨率和耗时、复用参数或调用本地 API。[配置指南](docs/images.md)
- **工作台**　「对话」支持流式回答、粘贴图片和 Markdown 渲染。「文档识别」可用视觉模型识别图片或 PDF，校对后可导出 Markdown、Word、Excel 或可搜索 PDF。
- **界面外观**　在「偏好设置」选择浅色、[深色](docs/screenshots/studio/workbench-dark.png)或跟随系统。
- **能耗统计**　分别查看整机与推理工具的用电量和电费，支持固定电价和峰谷电价。推理功耗为估算值。

| **选择版本 · 对比同一量化下的不同权重** | **图片生成 · 确认配套组件** |
| --- | --- |
| [![绿色勾区分常规版、MTP、plusIQ 和工具增强，已下载的版本单独标记](docs/screenshots/studio/editions.png)](docs/screenshots/studio/editions.png) | [![勾选生图权重和所需的文本编码器、VAE，查看合计下载量](docs/screenshots/studio/image-components.png)](docs/screenshots/studio/image-components.png) |

| **发现模型 · 浏览生图推荐与热门榜单** | **工作台 · 对照原文校对识别结果** |
| --- | --- |
| [![深色界面中的图片模型搜索、规模筛选和推荐卡片](docs/screenshots/studio/image-discovery.png)](docs/screenshots/studio/image-discovery.png) | [![查看 PDF 原文与识别出的表格](docs/screenshots/studio/workbench.png)](docs/screenshots/studio/workbench.png) |

| **能耗统计 · 查看近七天用电与电费** | **Token 用量 · 查看输入、输出与缓存复用** |
| --- | --- |
| [![整机与推理工具的用电量和电费](docs/screenshots/studio/energy.png)](docs/screenshots/studio/energy.png) | [![按小时统计 Token 用量](docs/screenshots/studio/tokens.png)](docs/screenshots/studio/tokens.png) |

点击截图查看大图。截图来自 0.2.0 的实际界面，模型、设备和统计读数为演示数据。[启动参数](docs/screenshots/studio/parameters.png) · [深色工作台](docs/screenshots/studio/workbench-dark.png)

### 首次运行

| 平台 | 可选推理工具 | 启动方式 |
| --- | --- | --- |
| macOS 14.4 及以上 · Apple Silicon | Splash、llama.cpp、stable-diffusion.cpp、MFLUX | 解压后打开 `ModelIsle.app` |
| Windows x64 | Atomic Engine、Strata、llama.cpp、stable-diffusion.cpp | 完整解压后运行 `ModelIsle.exe` |

便携包已包含 Qt 运行库。引擎和模型需另行下载，具体硬件和系统要求以所选引擎为准。安装推理工具时，Windows 需在 PATH 中提供 Python 3.10+，macOS 需使用支持 `tarfile` 的 `data` 过滤器的 Python 3。

模型和工具下载可按次选择系统默认、直连、HTTP 或 SOCKS5 代理。新工作空间默认遵循系统代理与例外规则。若提示代理连接失败，请检查 Windows 的代理设置和本地代理是否正在运行。

Windows 整机功率优先读取系统能源计量接口（EMI）。如果已运行 HWiNFO 并启用传感器共享内存，也可读取明确标为整机功率的瓦数。笔记本未接电时还可使用电池放电功率。接电时若硬件不提供整机数据，应用会说明原因，有显卡读数时显示「仅 GPU」，不据此计算整机电费。

1. 在「推理工具」安装与设备兼容的引擎。
2. 在「发现模型」浏览语言模型和图片生成模型的精选推荐与热门榜单，或输入模型名、`作者/仓库` 自由搜索，选择版本并下载。需要看图或识别文档时，请一并选择匹配的视觉投影。
3. 语言模型在「运行总览」启动服务后即可使用。生图模型可直接在「工作台」生成图片。模型更新和补齐组件请到「发现模型 → 更新与组件」，引擎安装和更新在「推理工具」完成。

默认工作目录为 `~/LLM`。可在偏好设置中更改，或设置 `MODELISLE_HOME` 指向独立的绝对路径。对话历史保存在本机，文档识别结果请在退出前导出。更多设置见[使用指南](docs/usage.md)。

<a id="build"></a>

## 开发者编译与部署

准备 C++20 编译器、CMake 3.25+、Ninja 和 Qt 6 桌面开发套件。Qt 需包含 Quick、Quick Controls 2、Network、Concurrent、Sql、PDF 和图像格式插件，运行测试还需要 Qt Test。克隆仓库后，在源码根目录执行对应平台的命令。

```sh
git clone https://github.com/xqcache/modelisle.git
cd modelisle
```

### macOS · Apple Silicon

安装 Xcode 命令行工具。CMake 优先使用已指定的 Qt 套件，也可设置 `QT_ROOT` 或将 `qtpaths6` 加入 PATH。发布版使用 Qt 6.8.3 构建。

```sh
cmake --workflow --preset macos-app
```

产物为 `../build/release/ModelIsle.app`，已包含 Qt 框架、QML 模块、SQLite 驱动和能耗采集程序。此命令完成本机临时签名和验签，不会启动应用。Release 默认只将 `ModelIsle.app` 安装到系统的 `/Applications/`，依赖均在应用包内。请先退出目标位置的旧版应用，再执行下面的安装命令。

```sh
cmake --install ../build/.cmake
```

<details>
<summary>运行 macOS 回归测试</summary>

```sh
cmake --preset macos
cmake --build --preset macos
ctest --preset macos
python3 -B tests/test_mac_tools.py
python3 -B tests/test_controller.py
```

[完整构建脚本](scripts/build.sh) 还会离屏验证打包后的应用，并执行相同的 Release 安装步骤。

</details>

### Windows · x64

使用 Visual Studio 2022 的 x64 Developer PowerShell，安装 MSVC x64 版 Qt。发布版使用 Qt 6.8.3 构建。将 `QT_ROOT` 指向所选 Qt 套件的根目录，或确保 PATH 中的 `qtpaths6` 来自该套件。

```powershell
if (!$env:QT_ROOT) { $env:QT_ROOT = qtpaths6 --query QT_INSTALL_PREFIX }
$env:Path = "$env:QT_ROOT\bin;$env:Path"
cmake --preset window-rel "-DCMAKE_PREFIX_PATH=$env:QT_ROOT"
cmake --build --preset window-rel
ctest --preset window-rel
python -I -B tests/test_windows_tools.py
```

将程序安装到独立目录，再部署 Qt 运行库和 QML 插件。

```powershell
cmake --install build/release --prefix "$PWD/portable"
windeployqt --release --qmldir qml --no-translations --no-compiler-runtime "portable/ModelIsle.exe"
Copy-Item "$env:VCToolsRedistDir\x64\Microsoft.VC143.CRT\*.dll" portable
windeployqt --release --no-plugins --no-translations --no-compiler-runtime "portable/bin/modelisle.exe" "portable/bin/modelisled.exe"
Copy-Item "$env:VCToolsRedistDir\x64\Microsoft.VC143.CRT\*.dll" portable/bin
Set-Content -Encoding ascii portable/bin/qt.conf "[Paths]`nPrefix = ..`nPlugins = ."
```

分发前检查 `portable/` 内的 `platforms/qwindows.dll`、`sqldrivers/qsqlite.dll`、`tls/qschannelbackend.dll` 和 `imageformats/` 插件。在未安装 Qt 的环境中验证启动、模型搜索和文档导入，再压缩整个目录。两平台分发时均需附上相应的第三方许可文件。

<a id="credits"></a>

## 致谢

感谢以下项目的维护者和贡献者，以及发布模型、量化权重与视觉组件的社区成员。

- [Splash](https://github.com/incoai/splash)、[llama.cpp](https://github.com/ggml-org/llama.cpp)、[Atomic Engine](https://github.com/AtomicBot-ai/atomic-engine) 和 [Strata](https://github.com/Niko1221/Strata) 提供本地推理能力。
- [stable-diffusion.cpp](https://github.com/leejet/stable-diffusion.cpp)、[MFLUX](https://github.com/mflux-community/mflux) 提供图片生成能力。[uv](https://github.com/astral-sh/uv) 用于管理独立 Python 环境。
- [Hugging Face](https://huggingface.co/) 和 [HF Mirror](https://hf-mirror.com/) 提供模型仓库与下载服务。
- [Qt](https://www.qt.io/) 提供跨平台界面、网络和 PDF 支持，[SQLite](https://sqlite.org/) 用于本机历史记录与统计。

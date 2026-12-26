#include "Client.h"
#include "Console.h"

namespace Cli {
namespace {
struct Entry {
    const char *name;
    const char *arguments;
    const char *en;
    const char *zh;
};

// One entry supplies both the command index and the first line of its manual.
const Entry commands[] = {
    {"", "", "Models", "模型管理"},
    {"draft", "COMMAND", "Find and link DFlash2 sources", "搜索和关联 DFlash2 来源"},
    {"search", "TEXT", "Search model repositories", "搜索模型仓库"},
    {"versions", "REPO", "List quantizations and edition IDs", "列出量化版本和版本 ID"},
    {"match", "REPO", "Recommend a version for this device", "匹配适合本机的版本"},
    {"pull", "REPO", "Download a model", "下载模型"},
    {"list", "", "List local models and author IDs", "列出本地模型和作者 ID"},
    {"check", "(MODEL | --alias NAME | --all)", "Check for changed model files", "检查模型文件更新"},
    {"update", "MODEL", "Update changed model files", "更新有变化的模型文件"},
    {"inspect", "MODEL", "Show local model details", "查看本地模型详情"},
    {"studiofile", "COMMAND", "Export, verify or import a pinned offline model", "导出、校验或导入固定版本的离线模型"},
    {"alias", "COMMAND", "Set or reset a local CLI alias", "设置或恢复本地模型别名"},
    {"rm", "MODEL", "Remove a local model, keeping shared files", "移除本地模型，保留共享文件"},
    {"", "", "Inference and chat", "推理与对话"},
    {"tui", "", "Open the interactive terminal dashboard", "打开交互式终端面板"},
    {"run", "MODEL [PROMPT]", "Chat or send a single prompt", "开始对话或单次提问"},
    {"serve", "MODEL", "Start a local inference service", "启动本地推理服务"},
    {"ps", "", "List background instances", "列出后台实例"},
    {"logs", "ID", "Show recent instance logs", "查看实例的近期日志"},
    {"stop", "(INSTANCE | MODEL | --alias NAME | --all)", "Stop a background instance", "停止后台实例"},
    {"image", "COMMAND", "Generate images and manage the shared queue", "生成图片与管理共享队列"},
    {"ocr", "FILE", "Recognize a local document using a vision instance", "用本机视觉实例识别文档"},
    {"chat", "COMMAND", "Manage local chat history", "管理本机对话历史"},
    {"", "", "Downloads and tools", "下载与工具"},
    {"downloads", "", "List download tasks", "列出下载任务"},
    {"download", "COMMAND", "Control a download task", "管理单个下载任务"},
    {"engine", "COMMAND", "Manage inference engines", "管理推理工具"},
    {"", "", "System", "系统管理"},
    {"doctor", "", "Check the workspace and hardware", "检查工作空间与硬件"},
    {"config", "COMMAND", "Read or change settings", "查看或修改设置"},
    {"daemon", "COMMAND", "Manage the background service", "管理后台服务"},
    {"status", "", "Show background service status", "查看后台服务状态"},
    {"gateway", "COMMAND", "Manage the local API gateway", "管理本机 API 网关"},
    {"version", "", "Print the version", "显示版本信息"},
    {"help", "[COMMAND]", "Show help for a command", "查看命令帮助"}
};

const Entry actions[] = {
    {"draft search","MODEL","Find candidate draft files","查找草稿模型来源"},
    {"draft link","MODEL --repo AUTHOR/REPO","Verify and link a draft","校验并关联草稿模型"},
    {"studiofile export", "MODEL DIR", "Write a new offline bundle", "将本地模型导出到新目录"},
    {"studiofile verify", "DIR", "Verify files against Studiofile", "按 Studiofile 校验文件"},
    {"studiofile import", "DIR", "Verify and install a local bundle", "校验并导入本地离线包"},
    {"image list","","Show local image profiles","列出本地生图配置"},
    {"image generate","PROMPT","Generate a PNG in the gallery","生成 PNG 并保存到图片库"},
    {"image jobs","","List pending and running jobs","查看排队和运行中的任务"},
    {"image status","ID","Show job state or result path","查看任务状态或结果路径"},
    {"image cancel","ID","Cancel one image job","取消指定生图任务"},
    {"image promote","ID","Run a queued job next","将指定任务移到下一位"},
    {"image release","","Unload the idle image worker","释放空闲的生图模型"},
    {"image start","","Start the local image API","启动本机生图 API"},
    {"image stop","","Stop the image API","停止生图 API"},
    {"alias set", "ID NAME", "Assign a custom alias", "指定自定义别名"},
    {"alias reset", "ID", "Restore the automatic alias", "恢复自动别名"},
    {"engine list", "", "List available engines and local versions", "列出支持的工具和本地版本"},
    {"engine check", "(ID | --all)", "Check for updates", "检查工具更新"},
    {"engine install", "ID", "Install an inference engine", "安装推理工具"},
    {"engine update", "ID", "Update an inference engine", "更新推理工具"},
    {"engine rollback", "ID", "Restore the previous version", "回退到上一版本"},
    {"download status", "ID", "Show task progress", "查看任务进度"},
    {"download pause", "ID", "Pause a transfer", "暂停下载"},
    {"download resume", "ID", "Resume a paused transfer", "继续下载"},
    {"download retry", "ID", "Retry a failed transfer", "重试失败的下载"},
    {"download cancel", "ID", "Cancel a transfer", "取消下载"},
    {"config list", "", "Show settings", "查看全部设置"},
    {"config get", "KEY", "Read one setting", "读取指定设置"},
    {"config set", "KEY VALUE", "Save a setting", "保存设置"},
    {"chat list", "", "List recent conversations", "列出最近的对话"},
    {"chat show", "ID", "Show a conversation", "查看对话内容"},
    {"chat rm", "ID", "Delete one saved conversation", "删除指定会话和消息"},
    {"chat clear", "", "Delete all saved chats in this workspace", "清空本工作空间的全部会话"},
    {"daemon start", "", "Start the background service", "启动后台服务"},
    {"daemon status", "", "Check service status", "查看后台服务状态"},
    {"daemon stop", "", "Stop the idle service", "停止空闲的后台服务"},
    {"daemon restart", "", "Restart the idle service", "重启空闲的后台服务"},
    {"gateway start", "", "Start the local API gateway", "启动本机 API 网关"},
    {"gateway status", "", "Check the gateway address", "查看网关地址"},
    {"gateway stop", "", "Stop the local API gateway", "停止本机 API 网关"}
};

QString row(const QString &label, const QString &description) {
    // Labels use ASCII only, so both locales start the description at column 25.
    return "  " + label.leftJustified(20) + "  " + description;
}

const Entry *findEntry(const QString &topic) {
    if (topic.isEmpty()) return nullptr;
    for (const auto &cmd : commands) if (topic == cmd.name) return &cmd;
    for (const auto &action : actions) if (topic == action.name) return &action;
    return nullptr;
}

QString commandName(const QStringList &args) {
    const auto cmd = args.value(0);
    return cmd=="remove" || cmd=="delete" ? QStringLiteral("rm") : cmd;
}

QString render(const QString &topic) {
    QStringList lines;
    const auto program = QStringLiteral("modelisle ");
    const auto usage = tr("Usage: ", "用法：") + program;
    if (topic.isEmpty()) {
        lines << usage + "[OPTION]... COMMAND [ARG]..."
              << tr("ModelIsle CLI — manage and run local models.",
                    "ModelIsle CLI — 管理和运行本地模型。");
        for (const auto &entry : commands) {
            const auto title = tr(entry.en, entry.zh);
            if (!*entry.name) lines << "" << title;
            else lines << row(entry.name, title);
        }
    } else {
        const auto *entry = findEntry(topic);
        if (!entry) fail(2, tr("Unknown help topic. Try 'modelisle --help'.",
                               "未找到此命令，请运行 modelisle --help 查看命令列表。"));
        auto args = QString::fromLatin1(entry->arguments);
        if (args.startsWith("MODEL")) args.replace(0,5,"(MODEL | --alias NAME)");
        lines << usage + topic + " [OPTION]..." + (args.isEmpty() ? "" : " " + args)
              << tr(entry->en,entry->zh);
        if (args == "COMMAND") {
            lines << "" << tr("Commands", "子命令");
            for (const auto &action : actions) {
                const QString name = action.name;
                if (!name.startsWith(topic + " ")) continue;
                lines << row((name.section(' ',1) + " " + action.arguments).trimmed(),
                             tr(action.en,action.zh));
            }
        }
    }

    lines << "" << tr("Options", "选项");
    auto option = [&](const char *label, const char *en, const char *zh) {
        lines << row(label,tr(en,zh));
    };
    const bool run = topic=="run", pull = topic=="pull";
    const bool versions = topic=="versions" || topic=="match" || pull;
    const bool engine = topic=="engine install" || topic=="engine update";
    const bool update = topic=="update";
    const bool modelVersion = topic=="check" || update;
    const bool draft = topic.startsWith("draft ");
    if (draft || modelVersion) option("    --engine ID","Draft engine (with --draft for check/update)","选择草稿模型推理工具，检查和更新时配合 --draft");
    if (topic=="draft search") option("    --query TEXT","Author, keyword, repository or URL","作者、关键词、仓库或网址");
    if (topic=="draft link") {
        option("    --file PATH","Exact repository file","指定仓库内文件路径");
        option("    --quant Q","Filter by quantization","按量化筛选");
        option("    --dry-run","Review without downloading","预览关联方案，不下载");
        option("    --yes","Confirm the binding change","确认更换关联");
        option("-d","Queue in background","加入后台队列");
    }
    const bool metadata = draft || versions || topic=="search" || modelVersion;
    if (run || topic=="serve" || topic=="inspect" || topic=="stop" || topic=="rm" || modelVersion || draft)
        option("    --alias NAME","Select a local model by alias instead of ID","使用本地模型别名代替 ID");
    if (topic=="studiofile export") {
        option("    --alias NAME","Select a local alias","按本地别名选择");
        option("    --quant Q","Filter local candidates by quantization","按量化筛选本地候选版本");
        option("    --manifest-only","Write only Studiofile after checking files","校验后只写清单");
    }
    if (topic=="studiofile verify")
        option("    --local","Check files in this workspace","校验当前工作目录中的模型文件");
    if (topic=="studiofile import")
        option("    --dry-run","Check the bundle and conflicts without writing","校验离线包与冲突，不写入");
    if (topic=="check") {
        option("    --all","Check installed models and drafts","检查全部已安装模型和草稿组件");
        option("    --draft","Check only linked drafts, or all with --all","只查关联的 DFlash2，配合 --all 查全部组件");
    }
    if (update) option("    --draft","Update only the linked DFlash2 draft","仅更新此模型关联的 DFlash2 草稿组件");
    if (topic=="engine check") option("    --all","Check all installed engines","检查全部已安装的推理工具");
    if (topic=="doctor") option("    --fix","Create missing directories","创建缺少的目录");
    if (topic=="search") {
        option("    --author NAME","Filter by author","按作者筛选");
        option("    --size SCALE","Filter by parameter count, e.g. 8B","按参数规模筛选，例如 8B");
    }
    if (run || topic=="serve") {
        option("    --engine ID","Choose an engine (default: llama)","指定推理工具，默认 llama");
        option("    --ctx SIZE","Override saved context, e.g. 4096 or 4K","本次覆盖已保存的上下文，例如 4096 或 4K");
        option("    --port PORT","Use this port instead of the saved or automatic port","本次使用指定端口，默认读取已保存的端口或自动分配");
    }
    if (run) {
        option("    --prompt TEXT","Send a single prompt","发送一次提问");
        option("    --temporary","Skip saving interactive chat history","不保存交互式对话历史");
    }
    if (run || topic=="serve" || topic=="ocr")
        option("    --allow-over-budget","Accept memory pressure for this launch only","仅本次允许超出建议内存预算");
    if (topic=="tui") {
        option("    --once","Print one snapshot and quit","打印一次快照后退出");
        lines << tr("  0 Overview  1 Models  2 Instances  3 Downloads  4 Images",
                    "  0 总览  1 模型  2 实例  3 下载  4 生图")
              << tr("  5 Discover  6 Engines  7 Chats  8 Preferences",
                    "  5 发现  6 工具  7 会话  8 设置")
              << tr("  Tab switches panels, arrows select, ? shows keys, q quits.",
                    "  Tab 切换页面，方向键选择，? 查看按键，q 退出。")
              << tr("  In prompts, Enter confirms and Esc cancels.",
                    "  在确认框中，Enter 确认，Esc 取消。")
              << tr("  Pipes, --json and --table always use snapshot mode.",
                    "  管道、--json 和 --table 自动使用快照模式。");
    }
    if (topic=="ocr") {
        option("    --instance ID","Select a running vision instance","选择运行中的视觉实例");
        option("    --model MODEL","Start or reuse a local vision model","启动或复用本地视觉模型");
        option("    --engine ID","Engine for --model (default: llama)","配合 --model 指定工具，默认 llama");
        option("    --prompt TEXT","Override recognition instructions","自定义识别要求");
        option("    --output PATH","Write Markdown to a new file","将 Markdown 写入新文件");
#ifdef STUDIO_PDF
        option("    --page N","Recognize one PDF page (default: all)","只识别第 N 页 PDF，默认全部");
#endif
    }
    if (topic=="image generate") {
        option("    --model NAME","Profile ID or name (default: selected)","配置 ID 或名称，默认使用当前配置");
        option("    --size WxH","Dimensions, e.g. 1024x1024","分辨率，如 1024x1024");
        option("    --steps N","Sampling steps","采样步数");
        option("    --cfg N","Guidance scale","引导系数");
        option("    --seed N","Seed (-1 for random)","种子，-1 为随机");
        option("    --negative TEXT","Negative prompt","负面提示词");
        option("    --init FILE","Reference image","参考图");
        option("    --strength N","Reference strength, 0 to 1","参考图强度，0 到 1");
        option("    --lora FILE","Local LoRA weights","本地 LoRA 文件");
        option("    --scale N","LoRA scale","LoRA 权重系数");
        option("    --output PATH","Also copy the PNG to a new file","另存 PNG 到新文件");
        option("-d","Return the job ID without waiting","后台生成并返回任务 ID");
    }
    if (topic=="image start") option("    --port PORT","Loopback port (default 8091)","本机监听端口，默认 8091");
    if (topic=="stop") option("    --all","Stop all instances instead of specifying an ID","停止全部后台实例，无需指定 ID");
    if (topic=="gateway start") option("    --port PORT","Listen on this port (default: 11435)","设置监听端口，默认 11435");
    if (pull || update || topic=="serve") option("-d","Run in the background","在后台运行");
    if (versions || run) option("    --quant Q","Select a quantization, e.g. Q4_K_M","指定量化类型，例如 Q4_K_M");
    if (versions) option("    --id ID","Select an exact edition from 'modelisle versions'","指定 modelisle versions 列出的版本 ID");
    if (metadata || run) option("    --offline","Use only local files and cached metadata","仅使用本地文件和缓存的元数据");
    if (metadata || run || engine || topic=="engine check") {
        option("    --direct","Connect without a proxy","本次直连");
        option("    --proxy URL","Use system, direct, http:// or socks5://","指定 system、direct、HTTP 或 SOCKS5 代理");
    }
    if (run) option("    --tool-proxy URL","Set the proxy for engine installation","单独指定安装工具使用的代理");
    if (run || pull || update) option("    --dry-run","Preview the plan without downloading weights","预览方案，不下载权重");
    const bool chatRemoval = topic=="chat rm" || topic=="chat clear";
    if (chatRemoval) option("    --dry-run","Preview which chats would be removed","预览删除范围，不删除会话");
    if (topic=="rm") option("    --dry-run","List affected files without changing them","预览移除范围，不修改文件");
    if (run || pull || update || engine || topic=="engine rollback" || topic=="rm" || chatRemoval || topic=="studiofile import")
        option("    --yes","Skip the confirmation prompt","跳过确认提示");
    option("-h, --help","Display this help and exit","显示帮助并退出");
    if (topic.isEmpty()) option("    --version","Print version information and exit","显示版本信息并退出");
    option("    --table","Draw table borders (incompatible with --json)","显示带边框的表格，与 --json 互斥");
    option("    --json","Write machine-readable JSON","以 JSON 格式输出");

    if (topic.isEmpty()) {
        lines << "" << tr("Try 'modelisle COMMAND --help' for details, e.g. 'modelisle run --help'.",
                          "运行 modelisle 命令 --help 查看详细用法，例如 modelisle run --help。");
    } else if (draft) {
        lines << "" << tr("Examples","示例")
              << "  modelisle draft search ID --engine llama --query AUTHOR"
              << "  modelisle draft link ID --engine llama --repo AUTHOR/REPO --file draft-Q8_0.gguf --dry-run";
    } else if (modelVersion) {
        lines << "" << tr("Match installed files only. Keep the current edition and quantization.",
                          "仅匹配已安装的文件，保留原版本类型和量化。")
              << "" << tr("Examples","示例") << "  " + program + topic + " ID"
              << "  " + program + topic + " --alias my-model" + (update ? " --dry-run" : "");
        if (update) lines << "  modelisle update ID --draft --direct";
        else lines << "  " + program + "check --all --direct" << "  " + program + "check ID --draft";
    } else if (chatRemoval) {
        lines << "" << tr("Desktop and CLI share this history. Deletion cannot be undone.",
                          "桌面端和命令行共用会话历史。删除后不可恢复。");
        if (topic=="chat clear")
            lines << tr("Includes chats older than the last 100 shown by 'chat list'.",
                        "清空范围包括 chat list 最近 100 条以外的全部历史。");
        else lines << tr("Use the full ID from 'modelisle chat list'.","请使用 modelisle chat list 的完整会话 ID。");
    } else if (topic=="alias" || topic.startsWith("alias ")) {
        lines << "" << tr("Use the ID from 'modelisle list'. The API name stays unchanged.",
                          "使用 modelisle list 中的 ID。修改别名不影响 API 名称。")
              << "" << tr("Examples", "示例") << "  " + program + "alias set ID my-model"
              << "  " + program + "alias reset ID";
    } else if (topic=="rm") {
        lines << "" << tr("Use an ID from 'modelisle list' or a unique name. Alias: remove.",
                          "使用 modelisle list 中的 ID 或唯一名称。也可使用 modelisle remove。")
              << tr("Move private weights to Trash. Keep shared files and chat history.",
                    "独占文件移到废纸篓，保留共享文件和对话历史。")
              << "" << tr("Example", "示例") << "  " + program + "rm MODEL --dry-run"
              << "  " + program + "rm --alias my-model --dry-run";
    } else if (topic=="serve" || topic=="inspect") {
        lines << "" << tr("Example", "示例") << "  " + program + topic + " --alias my-model";
    } else if (topic=="run") {
        lines << "" << tr("Examples", "示例") << "  modelisle run --alias my-model --offline"
              << "  modelisle run MODEL \"Hello\" --ctx 8K";
    } else if (metadata) {
        if (topic=="search") lines << "" << tr("Examples", "示例") << "  " + program + "search TEXT --table"
                                   << "  " + program + "search TEXT --json";
        if (topic!="search") lines << "" << tr("REPO is an author/repository pair.", "REPO 使用 作者/仓库名 格式。");
        if (pull) lines << "" << tr("Example", "示例") << "  " + program + "pull owner/repo --quant Q4_K_M --dry-run";
    } else if (topic=="config set") {
        lines << "" << "  modelisle config set language zh-CN" << "  modelisle config set models.proxy false";
    } else if (topic=="engine check") {
        lines << "" << tr("Example","示例") << "  modelisle engine check --all";
    } else if (topic=="engine") {
        lines << "" << tr("Try 'modelisle engine install --help' for installation options.",
                          "运行 modelisle engine install --help 查看安装选项。");
    }
    return lines.join('\n');
}
} // namespace

QString usageHelp(QStringList args) {
    args.removeAll("--json");
    args.removeAll("--table");
    const auto topic = commandName(args);
    const auto action = topic + " " + args.value(1);
    if (findEntry(action)) return render(action);
    return findEntry(topic) ? render(topic) : QString();
}

bool showHelp(QStringList args) {
    const bool explicitHelp = args.value(0)=="help";
    if (explicitHelp) args.removeFirst();
    const auto *cmd = findEntry(commandName(args));
    const bool group = cmd && QByteArrayView(cmd->arguments) == "COMMAND";
    if (!args.isEmpty() && !explicitHelp && !args.contains("--help") && !args.contains("-h")
        && !(group && args.size()==1)) return false;
    args.removeAll("-h");
    args.removeAll("--help");
    // Help must work without a mounted workspace and must never dispatch a command.
    if (initializeHome(true)) {
        const auto lang = read("config/settings.json").value("language").toString();
        chinese = Language::chinese(lang);
    }
    auto topic = commandName(args);
    const auto *entry = findEntry(topic);
    if (entry && QByteArrayView(entry->arguments)=="COMMAND" && args.size()>1 && !args[1].startsWith('-'))
        topic += " " + args[1];
    const auto help = render(topic);
    print({{"help",help}},help);
    return true;
}
} // namespace Cli

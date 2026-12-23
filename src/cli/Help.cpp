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
    {"search", "TEXT", "Search model repositories", "搜索模型仓库"},
    {"versions", "REPO", "List quantizations and edition IDs", "列出量化版本和版本 ID"},
    {"match", "REPO", "Recommend a version for this device", "匹配适合本机的版本"},
    {"pull", "REPO", "Download a model", "下载模型"},
    {"list", "", "List local models and author IDs", "列出本地模型和作者 ID"},
    {"inspect", "MODEL", "Show local model details", "查看本地模型详情"},
    {"rm", "MODEL", "Remove a local model, keeping shared files", "移除本地模型，保留共享文件"},
    {"", "", "Inference and chat", "推理与对话"},
    {"run", "MODEL [PROMPT]", "Chat or send a single prompt", "开始对话或单次提问"},
    {"serve", "MODEL", "Start a local inference service", "启动本地推理服务"},
    {"ps", "", "List background instances", "列出后台实例"},
    {"logs", "ID", "Show recent instance logs", "查看实例的近期日志"},
    {"stop", "ID", "Stop a background instance", "停止后台实例"},
    {"chat", "COMMAND", "Browse local chat history", "查看本机对话历史"},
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
    {"engine list", "", "List available engines and local versions", "列出支持的工具和本地版本"},
    {"engine check", "ID", "Check for updates", "检查工具更新"},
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

QString render(const QString &topic) {
    QStringList lines;
    const auto usage = tr("Usage: modelisle ", "用法：modelisle ");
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
        const Entry *entry = nullptr;
        for (const auto &c : commands) if (topic == c.name) entry = &c;
        for (const auto &a : actions) if (topic == a.name) entry = &a;
        if (!entry) fail(2, tr("Unknown help topic. Try 'modelisle --help'.",
                               "未找到此命令，请运行 modelisle --help 查看命令列表。"));
        const auto args = QString::fromLatin1(entry->arguments);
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
    const bool metadata = versions || topic=="search";
    if (topic=="doctor") option("    --fix","Create missing directories","创建缺少的目录");
    if (topic=="search") {
        option("    --author NAME","Filter by author","按作者筛选");
        option("    --size SCALE","Filter by parameter count, e.g. 8B","按参数规模筛选，例如 8B");
    }
    if (run || topic=="serve") {
        option("    --engine ID","Choose an engine (default: llama)","指定推理工具，默认 llama");
        option("    --ctx SIZE","Set context length, e.g. 4096 or 4K","设置上下文长度，例如 4096 或 4K");
        option("    --port PORT","Bind to a local port (default: automatic)","指定本机端口，默认自动分配");
    }
    if (run) {
        option("    --prompt TEXT","Send a single prompt","发送一次提问");
        option("    --temporary","Skip saving interactive chat history","不保存交互式对话历史");
    }
    if (topic=="stop") option("    --all","Stop all instances instead of specifying an ID","停止全部后台实例，无需指定 ID");
    if (topic=="gateway start") option("    --port PORT","Listen on this port (default: 11435)","设置监听端口，默认 11435");
    if (pull || topic=="serve") option("-d","Run in the background","在后台运行");
    if (versions || run) option("    --quant Q","Select a quantization, e.g. Q4_K_M","指定量化类型，例如 Q4_K_M");
    if (versions) option("    --id ID","Select an exact edition from 'modelisle versions'","指定 modelisle versions 列出的版本 ID");
    if (metadata || run) option("    --offline","Use only local files and cached metadata","仅使用本地文件和缓存的元数据");
    if (metadata || run || engine || topic=="engine check") {
        option("    --direct","Connect without a proxy","本次直连");
        option("    --proxy URL","Use system, direct, http:// or socks5://","指定 system、direct、HTTP 或 SOCKS5 代理");
    }
    if (run) option("    --tool-proxy URL","Set the proxy for engine installation","单独指定安装工具使用的代理");
    if (run || pull) option("    --dry-run","Preview the plan without downloading weights","预览方案，不下载权重");
    if (topic=="rm") option("    --dry-run","List affected files without changing them","预览移除范围，不修改文件");
    if (run || pull || engine || topic=="engine rollback" || topic=="rm")
        option("    --yes","Skip the confirmation prompt","跳过确认提示");
    option("-h, --help","Display this help and exit","显示帮助并退出");
    if (topic.isEmpty()) option("    --version","Print version information and exit","显示版本信息并退出");
    option("    --table","Draw table borders (incompatible with --json)","显示带边框的表格，与 --json 互斥");
    option("    --json","Write machine-readable JSON","以 JSON 格式输出");

    if (topic.isEmpty()) {
        lines << "" << tr("Try 'modelisle COMMAND --help' for details, e.g. 'modelisle run --help'.",
                          "运行 modelisle 命令 --help 查看详细用法，例如 modelisle run --help。");
    } else if (topic=="rm") {
        lines << "" << tr("Use an ID from 'modelisle list' or a unique name. Alias: remove.",
                          "使用 modelisle list 中的 ID 或唯一名称。也可使用 modelisle remove。")
              << tr("Move private weights to Trash. Keep shared files and chat history.",
                    "独占文件移到废纸篓，保留共享文件和对话历史。")
              << "" << tr("Example", "示例") << "  modelisle rm MODEL --dry-run";
    } else if (topic=="run") {
        lines << "" << tr("Examples", "示例") << "  modelisle run MODEL --offline"
              << "  modelisle run MODEL \"Hello\" --ctx 8K";
    } else if (metadata) {
        if (topic=="search") lines << "" << tr("Examples", "示例") << "  modelisle search TEXT --table"
                                   << "  modelisle search TEXT --json";
        if (topic!="search") lines << "" << tr("REPO is an author/repository pair.", "REPO 使用 作者/仓库名 格式。");
        if (pull) lines << "" << tr("Example", "示例") << "  modelisle pull owner/repo --quant Q4_K_M --dry-run";
    } else if (topic=="config set") {
        lines << "" << "  modelisle config set language zh-CN" << "  modelisle config set models.proxy false";
    } else if (topic=="engine") {
        lines << "" << tr("Try 'modelisle engine install --help' for installation options.",
                          "运行 modelisle engine install --help 查看安装选项。");
    }
    return lines.join('\n');
}
} // namespace

bool showHelp(QStringList args) {
    const bool explicitHelp = args.value(0)=="help";
    if (!args.isEmpty() && !explicitHelp && !args.contains("--help") && !args.contains("-h"))
        return false;
    if (explicitHelp) args.removeFirst();
    args.removeAll("-h");
    args.removeAll("--help");
    // Help must work without a mounted workspace and must never dispatch a command.
    if (initializeHome(true)) {
        const auto lang = read("config/settings.json").value("language").toString();
        if (lang=="zh-CN" || lang=="en-US") chinese = lang=="zh-CN";
    }
    auto topic = args.value(0);
    if (topic=="remove" || topic=="delete") topic="rm";
    if (args.size()>1 && !args[1].startsWith('-')) {
        for (const auto &action : actions)
            if (QString::fromLatin1(action.name).startsWith(topic+" ")) {
                topic += " " + args[1];
                break;
            }
    }
    const auto help = render(topic);
    print({{"help",help}},help);
    return true;
}
} // namespace Cli

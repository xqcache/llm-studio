#include "Console.h"
#include "Client.h"
#include "ModelNames.h"
#include "engine/Registry.h"
#include "models/Match.h"
#include "models/Removal.h"
#include <QNetworkProxyFactory>
#include <limits>
#ifndef Q_OS_WIN
#include <sys/stat.h>
#endif

namespace Cli {
static void doctor(bool fix) {
    QStringList missing;
    for (const auto &sub : workspaceDirectories()) {
        auto dir = path(sub);
        if (fix && !QDir().mkpath(dir)) fail(1, tr("Cannot create ", "无法创建 ") + dir);
        if (!QFileInfo(dir).isDir() || !QFileInfo(dir).isWritable()) missing << sub;
    }
    const auto device = Match::deviceFor({});
    Map report{{"version", STUDIO_VERSION}, {"platform", QSysInfo::productType()},
               {"arch", QSysInfo::currentCpuArchitecture()}, {"home",home()}, {"homeSource",homeSource()},
               {"models",path("models")},{"engines",path("engines")},{"runtimes",path("runtimes")},
               {"ramGiB", device.ram},
               {"unifiedMemory",device.unified}, {"missing",missing}, {"ready",missing.isEmpty()}};
    QStringList lines{"ModelIsle " STUDIO_VERSION, QSysInfo::prettyProductName()+" · "+QSysInfo::currentCpuArchitecture(),
                      "RAM  " + QString::number(device.ram, 'f', 1) + " GiB", "LLM  " + home() + "  (" + homeSource() + ")"};
    lines << (missing.isEmpty() ? tr("Directories ready", "目录就绪") :
              tr("Missing or unwritable directories (doctor --fix): ", "缺少目录或无写权限 (doctor --fix)：") + missing.join(", "));
    print(report, lines.join('\n'));
}

static void config(QStringList args) {
    const QString file = "config/settings.json";
    Map prefs = readConfig(file);
    auto lang = prefs.value("language", "auto").toString();
    if (lang != "auto") chinese = lang.startsWith("zh");
    const auto verb = args.value(0);
    if (verb == "set" && args.size() == 3) {
        const auto key = args[1], value = args[2];
        if (!QDir().mkpath(path("run/studio-windows")) || !QDir().mkpath(path("config/profiles")))
            fail(1, tr("Cannot create settings directory", "无法创建设置目录"));
        QLockFile lock(path("run/studio.lock"));
        lock.setStaleLockTime(0);
        if (!lock.tryLock()) fail(3, tr("Workspace busy", "工作目录正忙"));
        Guard guard;
        if (!guard.locked) fail(3, tr("Workspace busy", "工作目录正忙"));
        prefs = readConfig(file);
        if (key == "models.proxy" && (value == "true" || value == "false"))
            prefs["modelDownloadProxy"] = value == "true";
        else if (key == "language" && QStringList{"auto","zh-CN","en-US"}.contains(value))
            prefs["language"] = value;
        else fail(2, "config set models.proxy true|false / language auto|zh-CN|en-US");
        if (!write(file, prefs)) fail(1, tr("Cannot save settings", "无法保存设置"));
        print({{"key",key},{"value",prefs.value(key == "language" ? "language" : "modelDownloadProxy")}},key+" = "+value);
        return;
    }
    Map values{{"language",lang},{"home",home()},{"models.proxy",modelProxy(prefs)},
               {"models.path",path("models")},{"engines.path",path("engines")}};
    if (verb == "get" && args.size() == 2) {
        auto key = args[1];
        if (!values.contains(key)) fail(4, tr("Unknown setting", "设置不存在"));
        print({{"key",key},{"value",values[key]}}, values[key].toString());
    } else if (args == QStringList{"list"}) {
        QStringList lines;
        for (auto i = values.cbegin(); i != values.cend(); ++i) lines << i.key()+" = "+i.value().toString();
        print(values,lines.join('\n'));
    } else fail(2,tr("Invalid or missing arguments.","参数有误或不完整。"));
}

// Older imports only recorded sizes per shard. Match the catalog's weight-only total.
static qint64 localWeightBytes(const Map &model) {
    const auto recorded = model.value("bytes").toLongLong();
    if (recorded > 0) return recorded;

    qint64 total = 0;
    int parts = 0;
    for (const auto &item : model.value("files").toList()) {
        const auto file = item.toMap();
        if (file.value("role") != "weight") continue;
        auto size = file.value("size").toLongLong();
        if (size <= 0) {
            const auto rel = file.value("path").toString();
            if (!under(home(), "models/" + rel)) return 0;
            const QFileInfo info(path("models/" + rel));
            if (!info.isFile()) return 0;
            size = info.size();
        }
        if (size <= 0 || size > std::numeric_limits<qint64>::max() - total) return 0;
        total += size;
        ++parts;
    }
    return parts == model.value("parts", parts).toInt() ? total : 0;
}

Map localSummary(const Map &model, const ModelNames &names) {
    auto row = summary(model);
    row["cliAlias"] = names.alias(model);
    const auto bytes = localWeightBytes(model);
    if (bytes > 0) row["bytes"] = bytes;
    return row;
}

static void local(const QStringList &args) {
    const auto entries = models();
    const ModelNames names;
    if (args[0]=="inspect") {
        auto rest = args.mid(1);
        const auto selector = takeSelector(rest);
        if (!rest.isEmpty()) fail(2,"Unexpected arguments");
        const auto selected = names.resolve(entries,selector);
        auto m = localSummary(selected,names);
        m.insert(modelLocation(selected));
        print(m,QString::fromUtf8(QJsonDocument::fromVariant(m).toJson()).trimmed());
    } else {
        List rows;
        for (const auto &item : entries) {
            auto row = localSummary(item.toMap(),names);
            const auto bytes = row.value("bytes").toLongLong();
            if (!json) {
                row["alias"] = row.value("cliAlias");
                if (bytes > 0) row["size"] = QLocale::c().formattedDataSize(bytes, 2);
            }
            rows << row;
        }
        table(rows,{"id","name","author","quant","editionLabel","size","alias"});
    }
}

static void removeModel(QStringList args) {
    const bool dry = args.removeAll("--dry-run")>0;
    const bool yes = args.removeAll("--yes")>0;
    const auto selector = takeSelector(args);
    if (!args.isEmpty())
        fail(2,tr("Unexpected arguments.","参数过多。"));
    auto entries = models();
    const auto id = idOf(ModelNames().resolve(entries,selector));
    const auto plan = ModelRemoval::preview(entries,id);
    if (plan.error!=ModelRemoval::Error::None) fail(3,ModelRemoval::message(plan.error,chinese));
    Map report{{"id",id},{"bytes",plan.bytes},{"files",plan.files},{"shared",plan.shared},
               {"dryRun",dry},{"removed",false}};
    QStringList lines{tr("Remove local model ","移除本地模型 ") + id,
                      tr("Move to Trash: ","移到废纸篓：") + QLocale().formattedDataSize(plan.bytes)};
    for (const auto &file : plan.files) lines << "  " + file;
    for (const auto &file : plan.shared) lines << tr("  Keep shared: ","  保留共享文件：") + file;
    if (dry) return print(report,lines.join('\n'));
    if (!yes) confirm(lines.join('\n'));

    // Never wait for interactive input with a writer lock held.
    if (!QDir().mkpath(path("run/studio-windows"))) fail(1,ModelRemoval::message(ModelRemoval::Error::Write,chinese));
    QLockFile lock(path("run/studio.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) fail(3,tr("Workspace busy. Finish active downloads or try again.",
                                 "工作空间正忙，请等待下载完成或稍后重试。"));
    readConfig("config/settings.json");
    if (!readConfig("config/downloads.json").value("pending").toList().isEmpty())
        fail(3,ModelRemoval::message(ModelRemoval::Error::Busy,chinese));
    QString retained;
    const auto error = ModelRemoval::apply(entries,id,plan,retained);
    if (error!=ModelRemoval::Error::None)
        fail(error==ModelRemoval::Error::Write ? 1 : 3, ModelRemoval::message(error,chinese) +
             (retained.isEmpty() ? QString() : " · " + retained));
    report["removed"] = true;
    auto result = tr("Removed local model ","已移除本地模型 ") + id;
    if (!retained.isEmpty()) {
        report["retainedPath"] = retained;
        result += tr("\nTrash unavailable. Files kept in ","\n废纸篓不可用，文件保留在 ") + retained;
    }
    print(report,result);
}

static int execute(QStringList args) {
    json = args.removeAll("--json") > 0;
    chinese = QLocale::system().language() == QLocale::Chinese;
    const bool wantTable = args.removeAll("--table") > 0;
    if (wantTable && json)
        fail(2, tr("Choose either --table or --json.", "--table 和 --json 只能选一个。"));
    if (showHelp(args)) return 0;
    const QString cmd = args.value(0);
    bordered = wantTable;
    if (args.size() == 1 && (cmd == "--version" || cmd == "version")) {
        print({{"version",STUDIO_VERSION},{"protocol",1}}, "ModelIsle CLI " STUDIO_VERSION);
        return 0;
    }
    if (!initializeHome(true)) fail(1, tr("Workspace unavailable. Reconnect the drive or set MODELISLE_HOME to an absolute workspace directory.",
                                            "工作目录不可用，请重新连接磁盘或将 MODELISLE_HOME 设为独立工作目录的绝对路径。"));
    const auto lang = read("config/settings.json").value("language").toString();
    if (lang == "zh-CN" || lang == "en-US") chinese = lang == "zh-CN";
    if (cmd=="tui") return tui(args.mid(1));
    if (cmd=="image" || cmd=="ocr") return media(args);
    if (cmd=="studiofile") { studiofile(args.mid(1)); return 0; }
    if (cmd=="alias") { changeAlias(args.mid(1)); return 0; }
    if (cmd=="rm" || cmd=="remove" || cmd=="delete") { removeModel(args.mid(1)); return 0; }
    if (cmd=="engine" && args.value(1)!="list") return engines(args.mid(1));
    if (QStringList{"search","versions","match","pull","check","update","downloads","download"}.contains(cmd))
        return catalog(args);
    if (QStringList{"gateway","daemon","ps","status","serve","run","stop","logs","chat"}.contains(cmd))
        return service(args);
    if (cmd == "doctor" && (args.size() == 1 || args.mid(1) == QStringList{"--fix"}))
        doctor(args.contains("--fix"));
    else if (cmd == "config") config(args.mid(1));
    else if ((cmd == "list" && args.size() == 1) || cmd == "inspect") local(args);
    else if (args == QStringList{"engine","list"}) {
        List rows;
        for (auto &spec : Registry::tools) {
            auto version = read(spec.directory()+"/studio-release.json").value("version").toString();
            if (version.isEmpty()) version = read(spec.directory()+"/release.json").value("version").toString();
            rows << Map{{"id",spec.id},{"name",spec.display},{"version",version},{"directory",path(spec.directory())}};
        }
        table(rows, {"id","name","version","directory"});
    } else fail(2, tr("Invalid command or arguments. See modelisle --help", "命令或参数无效，请查看 modelisle --help"));
    return 0;
}
}
int main(int argc,char **argv) {
#ifndef Q_OS_WIN
    umask(0077);
#endif
    QCoreApplication app(argc,argv);
    QNetworkProxyFactory::setUseSystemConfiguration(true);
    try {
        return Cli::execute(app.arguments().mid(1));
    } catch (const Cli::Failure &e) {
        auto message = e.message;
        Data::Map failure{{"error",message},{"code",e.code}};
        if (e.code == 2) {
            const auto help = Cli::usageHelp(app.arguments().mid(1));
            if (!help.isEmpty()) {
                failure["help"] = help;
                message += "\n\n" + help;
            }
        }
        Cli::send(stderr, Cli::json ? Cli::encode(failure) : message.toUtf8() + '\n');
        return e.code;
    }
}

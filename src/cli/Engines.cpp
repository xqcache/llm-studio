#include "Client.h"
#include "UpdateChecks.h"
#include "DownloadProgress.h"
#include "Routes.h"
#include "daemon/Protocol.h"
#include "engine/Tools.h"

namespace Cli {
namespace {
void waitForTools(Tools &tools) {
    if (!tools.property("busy").toBool()) return;
    QEventLoop loop;
    QObject::connect(&tools,&Tools::changed,&loop,[&]{
        if (!tools.property("busy").toBool()) loop.quit();
    });
    loop.exec();
}

void selectChannel(Tools &tools, int index) {
#ifdef Q_OS_WIN
    const auto row = tools.engines().at(index).toMap();
    const int installed = row.value("installedChoice",-1).toInt();
    if (installed >= 0) return tools.variant(index,installed);
    const auto targets = row.value("minCuda").toList();
    for (int i=0;i<targets.size();++i) if (targets[i].toInt()==0) tools.variant(index,i);
#else
    Q_UNUSED(tools)
    Q_UNUSED(index)
#endif
}

int checkAllEngines(const QString &route) {
    Tools tools;
    const auto entries = tools.engines();
    QList<int> installed;
    for (int i=0;i<entries.size();++i) {
        const auto entry = entries.at(i).toMap();
        if (entry.value("current").toString().isEmpty()) continue;
        installed << i;
        if (entry.value("custom").toBool()) continue;
        selectChannel(tools,i);
        if (!json) send(stderr,(tr("Checking ","正在检查 ") + idOf(entry) + "…\n").toUtf8());
        tools.check(i,route);
    }
    waitForTools(tools);
    const auto checked = tools.engines();
    List results;
    for (int i : installed) {
        const auto row = checked.at(i).toMap();
        Map item{{"kind","engine"},{"id",idOf(row)},{"current",row.value("current")},{"route",route},
                 {"directory",QDir::toNativeSeparators(row.value("directory").toString())}};
        if (row.value("custom").toBool()) item["reason"] = tr("Unmanaged installation","外部管理");
        else if (row.value("version").toString().isEmpty()) {
            const auto *job = row.value("task").value<Tools *>();
            item["error"] = job->property("status").toString();
        } else {
            item["version"] = row.value("version");
            item["available"] = row.value("available");
        }
        results << item;
    }
    return reportChecks(results,true);
}
} // namespace

static int executeEngine(QStringList args, const QString &preface, bool quiet, Map *review) {
    const auto route = takeRoute(args,true);
    if (args==QStringList{"check","--all"}) return checkAllEngines(route);
    if (args.contains("--all")) fail(2,tr("--all is only valid with engine check","--all 仅用于单独检查全部工具"));
    bool yes = args.removeAll("--yes")>0;
    const auto action = args.value(0);
    if (args.size()!=2 || !QStringList{"check","install","update","rollback"}.contains(action))
        fail(2,tr("Invalid or missing arguments.","参数有误或不完整。"));
    int index = 0;
    while (index < Registry::tools.size() && Registry::tools[index].id!=args[1]) ++index;
    if (index==Registry::tools.size()) fail(4,tr("Engine not available on this platform","当前平台不提供该引擎"));
    if (!QDir().mkpath(path("run/studio-windows")) || !QDir().mkpath(path("cache/downloads")))
        fail(1,"Cannot create installation directories");
    Tools tools;
    auto row = [&]{return tools.engines().at(index).toMap();};
    const bool rollback = action=="rollback";
    auto before = row()["current"].toString();
    if (action=="install" && !before.isEmpty()) fail(3,"Already installed. Use engine update");
    if ((action=="update" || rollback) && before.isEmpty()) fail(4,"Engine not installed");
    if (action!="check" && row()["custom"].toBool()) fail(3,"Cannot replace unmanaged installation");
    selectChannel(tools,index);
    if (!rollback) {
        if (!review && !json) send(stderr,tr("Checking for updates…\n","正在检查更新…\n").toUtf8());
        tools.check(index,route);
        waitForTools(tools);
    }
    auto meta = row();
    const auto target = meta[rollback?"backup":"version"].toString();
    if (target.isEmpty()) fail(1,rollback ? "Backup unavailable" : tools.property("status").toString());
    Map result{{"route",route},{"id",args[1]},{"current",before},{"version",target},{"source",Registry::tools[index].release},
               {"packages",meta["packages"]},{"available",meta["available"]}};
    if (review && action!="check" && (review->value("version")!=target || review->value("current")!=before))
        fail(3,tr("Version changed. Check again.","版本已变化，请重新检查"));
    const auto directory = QDir::toNativeSeparators(meta["directory"].toString());
    const auto location = tr("Install directory: ","安装目录：") + directory;
    result["directory"] = directory;
    QString plan = args[1]+" · "+target+" · "+Registry::tools[index].release+" · "+route;
    for (const auto &v : meta["packages"].toList()) plan += "\n"+v.toMap().value("name").toString();
    if (action=="check" || (!rollback && !meta["available"].toBool())) {
        if (!before.isEmpty()) plan += "\n" + location;
        if (review) *review=result;
        else print(result,plan);
        return 0;
    }
    if (!yes) confirm(preface+plan);
    QLockFile lock(path("run/cli-tools.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) fail(3,"Engine operation in progress");
    QLockFile desktop(path("run/studio.lock"));
    desktop.setStaleLockTime(0);
    if (!desktop.tryLock()) fail(3,"Workspace in use");
    const auto state = Ipc::call({{"op","status"}});
    if ((state.contains("error") && state.value("code").toInt()!=4) || !state.value("instances").toList().isEmpty())
        fail(3,"Check running instances before modifying tools");
    if (before!=row()["current"].toString()) fail(3,"Installed version changed");
    auto *job = meta["task"].value<Tools *>();
    DownloadProgress progress;
    bool downloading = false;
    QObject observer;
    QObject::connect(job, &Tools::progressChanged, &observer, [&] {
        if (review || json) return;
        if (job->downloading()) {
            downloading = true;
            const auto total = job->totalBytes() > 0 ? job->totalBytes() : meta["size"].toLongLong();
            progress.update(job->downloadedBytes(), total, job->speed());
        } else if (downloading) {
            downloading = false;
            progress.finish();
            if (job->property("busy").toBool())
                send(stderr,tr("Verifying SHA-256 and installing…\n","正在校验 SHA-256 并安装…\n").toUtf8());
        }
    });
    if (!review && !json) send(stderr, (rollback ? tr("Rolling back…\n","正在回退…\n")
                                      : tr("Preparing download…\n","正在准备下载…\n")).toUtf8());
    tools.install(index,rollback,route);
    waitForTools(tools);
    if (row()["current"].toString()!=target) fail(1,tools.property("status").toString());
    result["current"] = target;
    const auto summary = args[1] + " " + (before.isEmpty() ? target : before + " → " + target);
    if (review) *review=result;
    else if (!quiet) print(result,summary + "\n" + location);
    else if (!json) send(stderr,(location + "\n").toUtf8());
    return 0;
}

int engines(QStringList args, const QString &preface, bool quiet) {
    return executeEngine(args,preface,quiet,nullptr);
}

Map tuiEngine(QString action,QString id,QString route,Map reviewed) {
    executeEngine({action,id,"--proxy",route,"--yes"},{},true,&reviewed);
    return reviewed;
}
}

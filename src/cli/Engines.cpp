#include "Client.h"
#include "Routes.h"
#include "daemon/Protocol.h"
#include "engine/Tools.h"

namespace Cli {
int engines(QStringList args, const QString &preface, bool quiet) {
    const auto route = takeRoute(args,true);
    bool yes = args.removeAll("--yes")>0;
    const auto action = args.value(0);
    if (args.size()!=2 || !QStringList{"check","install","update","rollback"}.contains(action))
        fail(2,"modelisle engine check|install|update|rollback ID [--yes]");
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
    auto wait = [&] {
        if (!tools.property("busy").toBool()) return;
        QEventLoop loop;
        QObject::connect(&tools,&Tools::changed,&loop,[&]{
            if (!tools.property("busy").toBool()) loop.quit();
        });
        loop.exec();
    };
#ifdef Q_OS_WIN
    // Select the CPU fallback when available and no device has been verified.
    const auto targets = row()["minCuda"].toList();
    for (int i=0;i<targets.size();++i) if (targets[i].toInt()==0) tools.variant(index,i);
#endif
    if (!rollback) {
        tools.check(index,route);
        wait();
    }
    auto meta = row();
    const auto target = meta[rollback?"backup":"version"].toString();
    if (target.isEmpty()) fail(1,rollback ? "Backup unavailable" : tools.property("status").toString());
    Map result{{"route",route},{"id",args[1]},{"current",before},{"version",target},{"source",Registry::tools[index].release},
               {"packages",meta["packages"]},{"available",meta["available"]}};
    QString plan = args[1]+" · "+target+" · "+Registry::tools[index].release+" · "+route;
    for (const auto &v : meta["packages"].toList()) plan += "\n"+v.toMap().value("name").toString();
    if (action=="check" || (!rollback && !meta["available"].toBool())) {
        print(result,plan);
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
    tools.install(index,rollback,route);
    wait();
    if (row()["current"].toString()!=target) fail(1,tools.property("status").toString());
    result["current"] = target;
    if (!quiet) print(result,tools.property("status").toString());
    return 0;
}
}

#include "Instances.h"
#if defined(Q_OS_MACOS)
#include <libproc.h>
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#include <psapi.h>
#endif
#include "models/Removal.h"
#include "engine/Registry.h"
#include "models/Match.h"
using namespace Data;
using Ipc::error;

namespace {
// Resident process memory excludes separate device allocations. Do not
// substitute the on-disk weight size when the OS cannot provide this value.
qint64 residentBytes(qint64 pid) {
    if (pid <= 0) return 0;
#if defined(Q_OS_MACOS)
    proc_taskinfo info{};
    if (proc_pidinfo(int(pid),PROC_PIDTASKINFO,0,&info,sizeof info)==sizeof info)
        return qint64(info.pti_resident_size);
#elif defined(Q_OS_WIN)
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ,FALSE,DWORD(pid));
    if (process) {
        PROCESS_MEMORY_COUNTERS counters{};
        const bool ok = GetProcessMemoryInfo(process,&counters,sizeof counters);
        CloseHandle(process);
        if (ok) return qint64(counters.WorkingSetSize);
    }
#elif defined(Q_OS_LINUX)
    QFile status("/proc/"+QString::number(pid)+"/status");
    if (status.open(QIODevice::ReadOnly)) {
        for (const auto &line : status.readAll().split('\n'))
            if (line.startsWith("VmRSS:")) return line.simplified().split(' ').value(1).toLongLong()*1024;
    }
#endif
    return 0;
}
struct Launch {
    QString program;
    QStringList args;
};
Launch llamaServer(const QString &file, const QString &vision, const Map &info) {
    auto server = path(Registry::find("llama")->directory() + "/llama-server");
#ifdef Q_OS_WIN
    server += ".exe";
#endif
    if (!QFileInfo(server).isExecutable()) server = QStandardPaths::findExecutable("llama-server");
    QStringList args{"--host","127.0.0.1","--port",info["port"].toString(),"--model",file,
                     "--alias",info["model"].toString(),"--ctx-size",info["context"].toString(),
                     "--parallel","1","--metrics"};
    if (vision.isEmpty()) args << "--no-mmproj";
    else args << "--mmproj" << vision;
    return {server,args};
}
using Adapter = Launch (*)(const QString &, const QString &, const Map &);
const QMap<QString, Adapter> adapters{{"llama",llamaServer}};
}

Instances::Instances() { loopback.setProxy(QNetworkProxy::NoProxy); }
bool Instances::busy() const {
    for (const auto &j : jobs) if (j.child) return true;
    return false;
}
List Instances::list() const {
    List items;
    for (const auto &j : jobs) {
        auto info = j.info;
        if (j.child) {
            const auto rss = residentBytes(j.child->processId());
            if (rss > 0) info["residentBytes"] = rss;
        }
        items << info;
    }
    return items;
}
void Instances::stop(Instance &job) {
    job.info["state"] = "stopping";
    auto *child = job.child;
    child->terminate();
    QTimer::singleShot(5000,child,[child] {
        if (child->state() != QProcess::NotRunning) child->kill();
    });
}

Map Instances::command(const Map &req) {
    const auto op = req.value("op").toString();
    if (op == "start") return launch(req);
    if (op != "stop" && op != "touch") return error(2,"Unknown operation");
    const auto key = req.value("id").toString();
    auto it = jobs.find(key);
    if (it == jobs.end()) return error(4,"Instance not found");
    if (req.contains("generation") && req.value("generation")!=it->info.value("generation"))
        return error(3,"Instance changed");
    if (op == "touch") {
        if (it->info["state"]!="ready") return error(3,"Instance not ready");
        it->activity.restart();
    }
    else if (it->child) stop(*it);
    else jobs.erase(it);
    return {{"id",key}};
}

Map Instances::launch(const Map &req) {
    QLockFile installing(path("run/cli-tools.lock"));
    installing.setStaleLockTime(0);
    if (!installing.tryLock()) return error(3,"Installation in progress");
    Guard guard;
    if (!guard.locked) return error(3,"Workspace busy");
    const auto engine = req.value("engine","llama").toString();
    auto adapter = adapters.value(engine);
    if (!adapter) return error(4,"No daemon adapter for requested engine");
    auto model = req.value("model").toString();
    QString weights, vision, modelId;
    qint64 bytes = 0;
    int count = 0;
    const auto file = req.value("file").toString();
    if (!file.isEmpty()) {
        if (!QDir::isAbsolutePath(file) || !file.endsWith(".gguf",Qt::CaseInsensitive))
            return error(2,"Expected absolute GGUF path");
        QFileInfo info(file);
        weights = info.canonicalFilePath();
        bytes = info.size();
        model = QFileInfo(weights).completeBaseName();
    } else {
        const auto entries = read("config/models.json").value("models").toList();
        const auto requestedId = req.value("modelId").toString();
        Map selected;
        for (auto &v : entries) {
            auto m = v.toMap();
            if (!requestedId.isEmpty()) {
                if (idOf(m) != requestedId) continue;
            } else if (model.isEmpty() || !QStringList{idOf(m),m["alias"].toString(),m["repo"].toString(),
                       m["family"].toString()}.contains(model, Qt::CaseInsensitive)) continue;
            if (!selected.isEmpty()) return error(3,"Ambiguous model. Specify a local ID");
            selected = m;
        }
        if (selected.isEmpty()) return error(4,"No matching local model");
        modelId = idOf(selected);
        model = selected.value("alias").toString();
        if (model.isEmpty()) model = idOf(selected);
        for (const auto &part : selected.value("files").toList()) {
            const auto f = part.toMap();
            const auto role = f.value("role").toString();
            if (role != "weight" && role != "vision") continue;
            const auto rel = f.value("path").toString();
            if (!under(path("models"),rel)) return error(2,"Invalid component path");
            QFileInfo item(path("models/"+rel));
            if (!item.isFile() || !item.isReadable() || item.size() != f.value("size").toLongLong())
                return error(4,"Missing or incomplete component: "+rel);
            if (role == "vision") vision = item.absoluteFilePath();
            else if (++count == 1) weights = item.absoluteFilePath();
            bytes += item.size();
        }
        if (count != selected.value("parts",count).toInt()) return error(4,"Missing model shards");
    }
    if (model.isEmpty() || model.size()>256 || !QFileInfo(weights).isFile() || bytes <= 0)
        return error(4,"No readable model weights");
    const auto ctx = req.value("context",4096).toInt();
    const int port = req.value("port",0).toInt();
    if (ctx < 512 || ctx > 1048576 || (port && (port < 1024 || port > 65535))) return error(2,"Invalid port or context");
    auto id = digest(engine + "\n" + weights + "\n" + vision + "\n" + QString::number(ctx)).left(16);
    const bool temporary = req.value("temporary").toBool();
    if (jobs.contains(id) && jobs[id].child) {
        auto &job = jobs[id];
        if (job.info["state"] == "stopping" || (port && port != job.info["port"].toInt()))
            return error(3,"Conflicting instance");
        job.activity.restart();
        if (!temporary) job.info["temporary"] = false;
        auto info = job.info;
        info["reused"] = true;
        return info;
    }
    qint64 used = bytes;
    for (auto &j : jobs) if (j.child) used += j.bytes;
    if (double(used)/1073741824. > Match::deviceFor({}).budget()) return error(3,"Model weights exceed memory budget");
    QTcpServer test;
    test.setProxy(QNetworkProxy::NoProxy);
    if (!test.listen(QHostAddress::LocalHost,quint16(port))) return error(3,"Requested port unavailable");
    Map info{{"model",model},{"engine",engine},{"port",test.serverPort()},{"id",id},
             {"context",ctx},{"temporary",temporary},{"state","starting"}};
    info["modelId"] = modelId.isEmpty() ? id : modelId;
    if (adapter==llamaServer) info["metricsFormat"] = "llamacpp";
    info["weightBytes"] = bytes;
    info["generation"] = QUuid::createUuid().toString(QUuid::Id128);
    // Direct file launches have per-context IDs. Protect the underlying weight too.
    const auto leaseKey = modelId.isEmpty() ? ModelRemoval::fileLeaseKey(weights) : modelId;
    QSharedPointer<QLockFile> lease;
    for (const auto &j : jobs)
        if (j.child && j.leaseKey==leaseKey) lease=j.lease;
    if (!lease) {
        lease = QSharedPointer<QLockFile>::create(path("run/model-"+digest(leaseKey)+".lock"));
        lease->setStaleLockTime(0);
        if (!lease->tryLock()) return error(3,"Model in use");
    }
    QSharedPointer<QLockFile> engineLease;
    for (const auto &j : jobs)
        if (j.child && j.info.value("engine")==engine) engineLease=j.engineLease;
    if (!engineLease) {
        engineLease = QSharedPointer<QLockFile>::create(path("run/engine-"+digest(engine)+".lock"));
        engineLease->setStaleLockTime(0);
        if (!engineLease->tryLock()) return error(3,"Engine busy");
    }
    const auto launch = adapter(weights,vision,info);
    if (launch.program.isEmpty()) return error(4,"Engine executable missing");
    auto *p = new QProcess(this);
    p->setWorkingDirectory(home());
    p->setStandardInputFile(QProcess::nullDevice());
    p->setProcessChannelMode(QProcess::MergedChannels);
    p->setStandardOutputFile(path("run/logs/"+id+".log"));
    test.close();
    p->start(launch.program,launch.args);
    if (!p->waitForStarted(2500)) {
        p->deleteLater();
        return error(1,"Engine failed to start");
    }
    auto &job = jobs[id];
    job = {p,info,{},bytes,false,lease,engineLease,leaseKey};
    job.activity.start();
    connect(p,&QProcess::finished,this,[this,id,p] {
        auto &j = jobs[id];
        if (j.info["state"] == "stopping") jobs.remove(id);
        else {
            j.child = nullptr;
            j.lease.clear();
            j.engineLease.clear();
            j.info["state"] = "failed";
        }
        p->deleteLater();
    });
    return info;
}

void Instances::tick() {
    for (auto it = jobs.begin(); it != jobs.end(); ++it) {
        auto &j = it.value();
        if (!j.child || j.info["state"]=="stopping") continue;
        if (j.info["temporary"].toBool() && j.activity.hasExpired(300000)) {
            stop(j);
            continue;
        }
        if (j.info["state"] != "starting" || j.probing) continue;
        QNetworkRequest req(QUrl("http://127.0.0.1:"+j.info["port"].toString()+"/v1/models"));
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        req.setTransferTimeout(2000);
        auto *reply = loopback.get(req);
        j.probing = true;
        connect(reply,&QNetworkReply::finished,this,[this,reply,key=it.key(),child=QPointer<QProcess>(j.child)] {
            reply->deleteLater();
            if (!child || !jobs.contains(key) || jobs[key].child!=child) return;
            auto &j = jobs[key];
            j.probing = false;
            if (reply->error() || j.info["state"]!="starting") return;
            const auto models = QJsonDocument::fromJson(reply->readAll()).object()["data"].toArray();
            for (const auto &v : models)
                if (v.toObject()["id"].toString()==j.info["model"].toString()) j.info["state"]="ready";
        });
    }
}

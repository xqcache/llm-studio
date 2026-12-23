#include "Downloads.h"
#include "Protocol.h"
using namespace Data;

int Downloads::active() const {
    int count = 0;
    if (library) for (auto &v : library->transfer.tasks()) {
        const auto phase = v.value<Transfer *>()->status()["phase"].toString();
        if (phase != "已暂停" && phase != "失败") ++count;
    }
    return count;
}
void Downloads::release() {
    if (library && !active()) {
        // Library reopens persisted jobs as paused. Keep terminal diagnostics
        // for watchers without blocking desktop access while nothing runs.
        for (auto &v : library->transfer.tasks()) {
            auto *t = v.value<Transfer *>();
            const auto state = t->status();
            if (state.value("phase")=="失败") failed.insert(t->modelId(),state);
        }
        library.reset();
        lock.reset();
    }
}
Map Downloads::command(const Map &req) {
    const auto action = req.value("action").toString();
    if (!library) {
        if (!QDir().mkpath(path("config/profiles")) || !QDir().mkpath(path("models")) ||
            !QDir().mkpath(path("cache/downloads")) || !QDir().mkpath(path("run/studio-windows")))
            return Ipc::error(1,"Cannot create workspace");
        // Until GUI IPC is active, never race the legacy desktop catalog writer.
        lock = std::make_unique<QLockFile>(path("run/studio.lock"));
        lock->setStaleLockTime(0);
        if (!lock->tryLock()) return Ipc::error(3,"Workspace in use by desktop");
        for (const auto &file : {"config/models.json","config/downloads.json","config/settings.json"}) {
            QFile f(path(file));
            if (f.exists() && (!f.open(QIODevice::ReadOnly) || !QJsonDocument::fromJson(f.readAll()).isObject())) {
                lock.reset();
                return Ipc::error(1,"Invalid workspace metadata");
            }
        }
        library = std::make_unique<Library>();
        QObject::connect(library.get(),&Library::message,library.get(),[this](QString message) { lastError=message; });
    }
    if (action=="pull" || action=="update") {
        if (active() >= 3) return Ipc::error(3,"Three active transfers; retry later");
        auto model = req.value("model").toMap();
        lastError.clear();
        const bool update = action=="update";
        const bool queued = update
            ? library->enqueueUpdate(model,req.value("base").toString(),req.value("proxy"))
            : library->enqueueVerified(model,req.value("proxy"));
        if (!queued) {
            if (!lastError.isEmpty()) return Ipc::error(3,lastError);
            return Ipc::error(3,update ? "Model changed or busy. Check again." : "Invalid, existing or conflicting model");
        }
        failed.remove(idOf(model));
        return {{"id",idOf(model)}};
    }
    auto id = req.value("id").toString();
    List items;
    for (const auto &v : library->transfer.tasks()) {
        auto *task = v.value<Transfer *>();
        if (action=="list") { items << failed.value(task->modelId(),task->status()); continue; }
        if (id!=task->modelId()) continue;
        if (action=="pause") task->pause();
        else if (action=="resume" || action=="retry") {
            if (active()>=3) return Ipc::error(3,"Three active transfers");
            failed.remove(id);
            task->resume();
        } else if (action=="cancel") {
            failed.remove(id);
            task->cancel();
            if (task->busy()) return Ipc::error(3,"Transfer cannot be canceled during verification");
            return {{"id",id},{"phase","canceled"}};
        } else if (action!="status") return Ipc::error(2,"Invalid download operation");
        return failed.value(id,task->status());
    }
    if (action=="list") return {{"items",items}};
    if (action=="status" && failed.contains(id)) return failed.value(id);
    if (action=="status" && !library->find(id).isEmpty()) return {{"id",id},{"phase","completed"}};
    return Ipc::error(4,"Download not found");
}

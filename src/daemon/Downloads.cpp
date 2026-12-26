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
List Downloads::statuses() const {
    List rows;
    if (library) for (const auto &v : library->transfer.tasks()) {
        auto *task = v.value<Transfer *>();
        rows << failed.value(task->modelId(),task->status());
    }
    return rows;
}
Map Downloads::snapshot() {
    // Observers must not repeatedly acquire the writer lock and reconstruct
    // paused transfers, or keep an otherwise idle automatic daemon alive.
    if (library) return {{"items",statuses()}};
    const auto modified = QFileInfo(path("config/downloads.json")).lastModified();
    if (!modified.isValid()) return {{"items",List{}}};
    if (savedAt==modified) return {{"items",inactive}};
    const auto result = command({{"action","list"}});
    release();
    return result;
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
        inactive = statuses();
        savedAt = QFileInfo(path("config/downloads.json")).lastModified();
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
        // Exclusive catalog writer, independent of the desktop window lifetime.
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
    const bool draft = action=="updateDraft";
    const bool selection = action=="enqueue";
    if (action=="pull" || action=="update" || draft || selection) {
        if (active() >= 3) return Ipc::error(3,"Three active transfers; retry later");
        const auto model = req.value("model").toMap();
        const auto record = req.value("record").toMap();
        const auto id = selection ? record.value("key").toString() : idOf(model);
        const auto base = req.value("base").toString();
        const auto proxy = req.value("proxy");
        lastError.clear();
        const bool update = action=="update" || draft;
        bool queued;
        if (selection) queued = library->enqueueRecord(record);
        else if (draft)
            queued = library->enqueueDraftUpdate(id,req.value("metadata").toMap(),base,proxy,req.value("choice").toMap());
        else if (update) queued = library->enqueueUpdate(model,base,proxy);
        else queued = library->enqueueVerified(model,proxy);
        if (!queued) {
            if (!lastError.isEmpty()) return Ipc::error(3,lastError);
            return Ipc::error(3,update ? "Model changed or busy. Check again." : "Invalid, existing or conflicting model");
        }
        failed.remove(id);
        draftRevisions.remove(id);
        if (draft || record.contains("draftUpdate")) {
            const auto choice=selection?record.value("draftChoice"):req.value("choice");
            draftEngines[id]=choice.toMap().value("engine","splash").toString();
            const auto revision = (selection?record.value("draftUpdate"):req.value("metadata")).toMap().value("sha").toString();
            draftRevisions.insert(id,revision);
            return {{"id",id},{"kind","draft"},{"revision",revision}};
        }
        return {{"id",id}};
    }
    auto id = req.value("id").toString();
    if (action=="list") return {{"items",statuses()}};
    for (const auto &v : library->transfer.tasks()) {
        auto *task = v.value<Transfer *>();
        if (id!=task->modelId()) continue;
        if (action=="pause") task->pause();
        else if (action=="resume" || action=="retry") {
            if (active()>=3) return Ipc::error(3,"Three active transfers");
            failed.remove(id);
            const auto state = task->status();
            if (state.value("kind")=="draft") {
                draftRevisions.insert(id,state.value("revision").toString());
                draftEngines[id]=state.value("engine","splash").toString();
            }
            else draftRevisions.remove(id);
            task->resume();
        } else if (action=="cancel") {
            failed.remove(id);
            task->cancel();
            if (library->transfer.contains(id)) return Ipc::error(3,"Transfer cannot be canceled during verification");
            draftRevisions.remove(id);
            return {{"id",id},{"phase","canceled"}};
        } else if (action!="status") return Ipc::error(2,"Invalid download operation");
        return failed.value(id,task->status());
    }
    if (action=="status" && failed.contains(id)) return failed.value(id);
    if (action=="status" && !library->find(id).isEmpty()) {
        if (draftRevisions.contains(id))
            return {{"id",id},{"phase","completed"},{"kind","draft"},{"engine",draftEngines.value(id)},{"revision",draftRevisions.value(id)}};
        return {{"id",id},{"phase","completed"}};
    }
    return Ipc::error(4,"Download not found");
}

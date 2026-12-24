#include "DesktopDownloads.h"
#include "daemon/Start.h"
#include <QtConcurrent>
using namespace Data;

DesktopDownloads::DesktopDownloads(Library &lib) : library(lib) {
    if (!library.sharedDownloads()) return;
    settingsTime = QFileInfo(path("config/settings.json")).lastModified();
    connect(&library,&Library::queueRequested,this,[this](const Map &record) {
        submit({{"op","download"},{"action","enqueue"},{"record",record}});
    });
    connect(&poll,&QTimer::timeout,this,&DesktopDownloads::synchronize);
    poll.start(1000);
    QTimer::singleShot(0,this,&DesktopDownloads::synchronize);
    connect(&watcher,&QFutureWatcher<Map>::finished,this,[this] {
        const auto result = watcher.result();
        running = false;
        if (result.contains("items")) {
            const auto before = library.transfer.tasks().size();
            library.transfer.synchronize(result.value("items").toList(),[this](QString action, QString id) {
                submit({{"op","download"},{"action",action},{"id",id}});
            });
            if (library.transfer.tasks().size() < before) emit library.draftsChanged();
        }
        const auto error = result.value("error").toString();
        if (!error.isEmpty() && error!=lastError) emit library.message("后台下载 · "+error);
        lastError = error;
        if (!commands.isEmpty()) synchronize();
        else library.setSubmitting(false);
    });
}

void DesktopDownloads::submit(Map command) {
    commands.enqueue(command);
    library.setSubmitting(true);
    synchronize();
}

void DesktopDownloads::synchronize() {
    if (running) return;
    const auto catalog = QFileInfo(path("config/models.json")).lastModified();
    if (initial || catalogTime != catalog) {
        catalogTime = catalog;
        library.refreshCatalogFromDisk();
    }
    const auto settings = QFileInfo(path("config/settings.json")).lastModified();
    if (settingsTime != settings) {
        settingsTime = settings;
        emit library.changed();
    }
    const auto request = commands.isEmpty() ? Map{} : commands.dequeue();
    const bool restore = initial && !read("config/downloads.json").value("pending").toList().isEmpty();
    initial = false;
    if (!restore && request.isEmpty() && !QFileInfo::exists(path("run/llmsd.lock"))) {
        if (library.transfer.busy() && read("config/downloads.json").value("pending").toList().isEmpty())
            library.transfer.synchronize({},{});
        return;
    }
    running = true;
    watcher.setFuture(QtConcurrent::run([request,restore]() -> Map {
        if (restore || !request.isEmpty()) {
            const auto started = Ipc::ensure(true);
            if (started.contains("error")) return started;
        }
        Map reply;
        if (!request.isEmpty()) reply = Ipc::call(request);
        auto list = Ipc::call({{"op","watchDownloads"}});
        if (list.value("code").toInt()==2)
            return Ipc::error(2,"请在现有任务完成后重启 modelisled 以使用共享下载");
        if (reply.contains("error")) list["error"] = reply["error"];
        else if (list.value("code").toInt()==4 && request.isEmpty()) return {};
        return list;
    }));
}

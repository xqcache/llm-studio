#include "Pictures.h"
#include "daemon/Start.h"
#include "engine/LaunchProfile.h"
#include "core/History.h"
#include <QtConcurrent>
using namespace Data;

// Keep model discovery and configuration local. Never start a daemon just to observe it.
void Pictures::share() {
    if (shared()) return;
    remote=[this](Map request) {
        const bool watch=request.value("action")=="watch";
        if (pending || (watch && observing)) {
            if (!watch) emit message("正在提交生图操作，请稍候");
            return false;
        }
        if (watch) observing=true;
        else { ++remoteRevision; pending=true; emit changed(); }
        request["op"]="image";
        auto *result=new QFutureWatcher<Map>(this);
        connect(result,&QFutureWatcher<Map>::finished,this,[this,result,watch,request,serial=remoteRevision] {
            result->deleteLater();
            const auto reply=result->result();
            if (watch) observing=false;
            else pending=false;
            if (pending || serial!=remoteRevision) return;
            if (reply.contains("error")) {
                if (!watch) emit message(reply.value("error").toString());
                else if (reply.value("code").toInt()==4) applyRemote({});
            } else {
                if (request.value("action")=="start") {
                    settings=read("config/pictures.json");
                    settings.remove("profiles");
                    emit catalogChanged();
                }
                applyRemote(reply);
            }
            if (!watch) emit changed();
        });
        result->setFuture(QtConcurrent::run([request,watch]() -> Map {
            if (!watch) {
                auto response=Ipc::ensure(true);
                if (response.contains("error")) return response;
                response=Ipc::call(request);
                if (response.contains("error")) return response;
            }
            return Ipc::call({{"op","image"},{"action","watch"}});
        }));
        return true;
    };
    auto *poll=new QTimer(this);
    connect(poll,&QTimer::timeout,this,[this]{ remote({{"action","watch"}}); });
    poll->start(1200);
    remote({{"action","watch"}});
}

void Pictures::applyRemote(Map report) {
    const auto next=report.value("items").toList();
    const auto loaded=report.value("loaded").toBool(), listening=report.value("listening").toBool();
    const auto active=report.value("active").toBool();
    const auto text=report.value("status","就绪").toString();
    const auto detail=report.value("progress").toString();
    const bool update=active || jobs!=next || remoteLoaded!=loaded || remoteListening!=listening ||
                      status!=text || progress!=detail || remoteActive!=active;
    remoteActive=active;
    remoteLoaded=loaded;
    remoteListening=listening;
    remoteClock=report.value("clock").toLongLong();
    progress=detail;
    status=text;
    if (jobs!=next) { jobs=next; emit jobsChanged(); }
    const auto latest=report.value("latest").toString();
    if (!latest.isEmpty() && latest!=lastImage) {
        lastImage=latest;
        records=History::pictures("image");
        emit historyChanged();
    }
    const auto failed=report.value("failed").toString();
    if (!failed.isEmpty() && failed!=lastFailure) {
        lastFailure=failed;
        emit message(text);
    }
    if (update) emit changed();
}

void Pictures::optimizeManaged(QString prompt, QString generation) {
    if (prompt.trimmed().isEmpty() || generation.isEmpty()) return;
    auto *watch=new QFutureWatcher<Map>(this);
    connect(watch,&QFutureWatcher<Map>::finished,this,[this,watch,prompt]{
        watch->deleteLater();
        const auto row=watch->result();
        if (row.isEmpty()) return emit message("语言实例已变更，请重新选择");
        QNetworkRequest req(QUrl(QString("http://127.0.0.1:%1/v1/chat/completions").arg(row.value("port").toInt())));
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        req.setHeader(QNetworkRequest::ContentTypeHeader,"application/json");
        LaunchProfile::authorize(req,row);
        polish(prompt,req,row.value("model").toString());
    });
    watch->setFuture(QtConcurrent::run([generation]() -> Map {
        const auto report=Ipc::call({{"op","observe"}});
        for (const auto &entry : report.value("instances").toList()) {
            const auto row=entry.toMap();
            if (row.value("generation")!=generation || row.value("state")!="ready") continue;
            if (!Ipc::call({{"op","touch"},{"id",idOf(row)},{"generation",generation}}).contains("error")) return row;
        }
        return {};
    }));
}

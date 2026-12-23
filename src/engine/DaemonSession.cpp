#include "DaemonSession.h"
#include "daemon/Start.h"
#include "core/History.h"
#include <QtConcurrent>

using namespace Data;

DaemonSession::DaemonSession() {
    network.setProxy(QNetworkProxy::NoProxy);
    connect(&poll,&QTimer::timeout,this,&DaemonSession::refresh);
    poll.start(2000);
    QTimer::singleShot(0,this,&DaemonSession::refresh);
}
DaemonSession::~DaemonSession() { cancel(); }
bool DaemonSession::available() const {
    auto path = QCoreApplication::applicationDirPath()+"/llmsd";
#ifdef Q_OS_WIN
    path += ".exe";
#endif
    return QFileInfo(path).isExecutable();
}
void DaemonSession::refresh() {
    if (checking || pendingAction) return;
    checking = true;
    auto *watch = new QFutureWatcher<Map>(this);
    connect(watch,&QFutureWatcher<Map>::finished,this,[this,watch] {
        checking = false;
        watch->deleteLater();
        if (!pendingAction) apply(watch->result());
    });
    const auto id = idOf(selected), gen = selection();
    const bool keep = generating() && !id.isEmpty();
    watch->setFuture(QtConcurrent::run([keep,id,gen] {
        if (keep) Ipc::call({{"op","touch"},{"id",id},{"generation",gen}});
        return Ipc::call({{"op","observe"}});
    }));
}
void DaemonSession::apply(const Map &report) {
    const auto next = report.value("instances").toList();
    const int nextPort = report.value("gateway").toMap().value("port").toInt();
    const auto message = report.value("code").toInt()==4 ? QString() : report.value("error").toString();
    if (rows!=next || port!=nextPort || error!=message) {
        rows = next;
        port = nextPort;
        error = message;
        emit servicesChanged();
    }
    if (selected.isEmpty()) return;
    bool live = false;
    for (const auto &v : rows) {
        const auto m = v.toMap();
        if (m["generation"]==selection() && m["state"]=="ready") live=true;
    }
    if (!live && ready) {
        cancel();
        ready = false;
        detail = "后台实例已断开，请重新选择服务";
        emit changed();
    }
    if (!generating() && !archiveModel.isEmpty()) {
        const auto recent = History::chats(archiveEngine,archiveModel);
        if (archives!=recent) { archives=recent; emit archivesChanged(); }
    }
}
void DaemonSession::issue(Map request) {
    if (pendingAction) return;
    pendingAction = true;
    emit servicesChanged();
    auto *watch = new QFutureWatcher<Map>(this);
    connect(watch,&QFutureWatcher<Map>::finished,this,[this,watch] {
        auto reply = watch->result();
        watch->deleteLater();
        pendingAction = false;
        if (reply.contains("error")) emit notice(reply["error"].toString());
        emit servicesChanged();
        refresh();
    });
    watch->setFuture(QtConcurrent::run([request] {
        if (request.value("op")=="start" || request.value("action")=="start") {
            auto result = Ipc::ensure(true);
            if (result.contains("error")) return result;
        }
        return Ipc::call(request);
    }));
}
void DaemonSession::serve(QString model, QString engine, int context) {
    if (model.isEmpty() || engine.isEmpty()) return;
    issue({{"op","start"},{"model",model},{"engine",engine},{"context",context},{"temporary",false}});
}
void DaemonSession::gateway(bool enable) {
    issue({{"op","gateway"},{"action",enable?"start":"stop"}});
}
void DaemonSession::stopInstance(QString generation) {
    if (generation.isEmpty()) return;
    for (const auto &v : rows) {
        const auto m = v.toMap();
        if (m["generation"]==generation) {
            issue({{"op","stop"},{"id",idOf(m)},{"generation",generation}});
            return;
        }
    }
    emit notice("实例已变化，请刷新后重试");
}
bool DaemonSession::select(QString generation) {
    if (generating()) return false;
    if (generation.isEmpty()) {
        selected.clear();
        ready = false;
        emit changed();
        emit servicesChanged();
        return true;
    }
    for (const auto &v : rows) {
        const auto m = v.toMap();
        if (m["generation"]!=generation || m["state"]!="ready") continue;
        const int endpoint = m["port"].toInt();
        if (endpoint<1024 || endpoint>65535) continue;
        if (selection()!=generation) newChat();
        selected = m;
        chatModel = m["model"].toString();
        setArchive(m["engine"].toString(),Ipc::archiveKey(m));
        chatRequest = QNetworkRequest(QUrl(QString("http://127.0.0.1:%1/v1/chat/completions").arg(endpoint)));
        chatRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        chatRequest.setTransferTimeout(120000);
        chatParameters = {{"temperature","auto"},{"replyLimit",qMin(4096,m["context"].toInt())}};
        images = false;
        ready = true;
        detail = "后台实例 · "+chatModel;
        capability = QString("端口 %1 · 上下文 %2 · 文本对话").arg(endpoint).arg(m["context"].toInt());
        emit changed();
        emit servicesChanged();
        return true;
    }
    return false;
}
// Verify ownership on the IPC channel immediately before posting any prompt.
void DaemonSession::postChat(QNetworkRequest request, QByteArray body) {
    const auto gen = selection(), id = idOf(selected);
    auto *watch = new QFutureWatcher<Map>(this);
    validating = watch;
    queuedChat = [this,request,body] { ChatSession::postChat(request,body); };
    connect(watch,&QFutureWatcher<Map>::finished,this,[this,watch,gen] {
        watch->deleteLater();
        if (validating!=watch || !queuedChat) return;
        auto send = std::exchange(queuedChat,{});
        if (selection()!=gen || watch->result().contains("error")) {
            ready = false;
            result = detail = "后台实例已变化，消息未发送";
            emit changed();
            emit responseChanged();
            return;
        }
        send();
    });
    watch->setFuture(QtConcurrent::run([id,gen] {
        return Ipc::call({{"op","touch"},{"id",id},{"generation",gen}});
    }));
    emit responseChanged();
}

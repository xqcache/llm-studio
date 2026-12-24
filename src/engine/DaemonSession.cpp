#include "DaemonSession.h"
#include "LaunchProfile.h"
#include "daemon/Start.h"
#include "daemon/LaunchMemory.h"
#include "daemon/Ocr.h"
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
    return QFileInfo(Ipc::daemonPath()).isExecutable();
}
namespace {
#ifdef Q_OS_MACOS
QString loginPath() {
    return QDir::homePath()+"/Library/LaunchAgents/app.modelisle.daemon.plist";
}
#elif defined(Q_OS_WIN)
const auto runKey=QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run");
#endif
}
bool DaemonSession::loginEnabled() const {
#ifdef Q_OS_MACOS
    return QFileInfo(loginPath()).isFile();
#elif defined(Q_OS_WIN)
    return QSettings(runKey,QSettings::NativeFormat).contains("ModelIsleDaemon");
#else
    return false;
#endif
}
void DaemonSession::setLoginEnabled(bool enable) {
    if (enable==loginEnabled()) return;
    bool ok=false;
    if (enable && !available()) return emit notice("未找到后台程序");
#ifdef Q_OS_MACOS
    const auto file=loginPath();
    if (!enable) ok=QFile::remove(file);
    else if (QDir().mkpath(QFileInfo(file).absolutePath())) {
        QSaveFile out(file);
        if (out.open(QIODevice::WriteOnly)) {
            QXmlStreamWriter xml(&out);
            xml.writeStartDocument();
            xml.writeStartElement("plist");
            xml.writeAttribute("version","1.0");
            xml.writeStartElement("dict");
            xml.writeTextElement("key","Label");
            xml.writeTextElement("string","app.modelisle.daemon");
            xml.writeTextElement("key","ProgramArguments");
            xml.writeStartElement("array");
            xml.writeTextElement("string",Ipc::daemonPath());
            xml.writeEndElement();
            xml.writeTextElement("key","RunAtLoad");
            xml.writeEmptyElement("true");
            if (homeOverridden()) {
                xml.writeTextElement("key","EnvironmentVariables");
                xml.writeStartElement("dict");
                xml.writeTextElement("key","MODELISLE_HOME");
                xml.writeTextElement("string",home());
                xml.writeEndElement();
            }
            xml.writeEndDocument();
            ok=!xml.hasError() && out.commit();
        }
    }
#elif defined(Q_OS_WIN)
    QSettings run(runKey,QSettings::NativeFormat);
    if (enable) run.setValue("ModelIsleDaemon","\""+QDir::toNativeSeparators(Ipc::daemonPath())+"\"");
    else run.remove("ModelIsleDaemon");
    run.sync();
    ok=run.status()==QSettings::NoError;
#endif
    if (!ok) emit notice("无法更改登录启动设置，请检查系统权限");
    emit loginChanged();
}
void DaemonSession::refresh() {
    if (checking || pendingAction) return;
    checking = true;
    auto *watch = new QFutureWatcher<Map>(this);
    connect(watch,&QFutureWatcher<Map>::finished,this,[this,watch] {
        checking = false;
        watch->deleteLater();
        if (!pendingAction) {
            const auto result=watch->result();
            if (!result.contains("error") || result.value("code").toInt()==4) apply(result);
            else if (error!=result.value("error").toString()) {
                error=result.value("error").toString();
                emit servicesChanged();
            }
        }
    });
    const auto id = idOf(selected), gen = selection();
    const bool keep = (generating() || pageActive) && !id.isEmpty();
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
        images = false;
        selected.clear();
        detail = "后台实例已断开，请重新选择服务";
        emit changed();
        emit servicesChanged();
    }
    if (!generating() && !archiveModel.isEmpty()) {
        const auto recent = History::chats(archiveEngine,archiveModel);
        if (archives!=recent) { archives=recent; emit archivesChanged(); }
    }
}
void DaemonSession::issue(Map request) {
    if (pendingAction) return;
    memoryRetry.clear();
    pendingAction = true;
    emit servicesChanged();
    auto *watch = new QFutureWatcher<Map>(this);
    connect(watch,&QFutureWatcher<Map>::finished,this,[this,watch,request] {
        auto reply = watch->result();
        watch->deleteLater();
        pendingAction = false;
        if (reply.contains("memoryConfirmation")) {
            memoryRetry=request;
            memoryRetry["memoryConfirmation"]=reply.value("memoryConfirmation");
            emit memoryWarning(LaunchMemory::describe(reply,true)+"。"+LaunchMemory::risk(true),
                               reply.value("memoryConfirmation").toString());
        } else if (reply.contains("error")) emit notice(LaunchMemory::describe(reply,true));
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
void DaemonSession::confirmMemory(QString token) {
    if (!token.isEmpty() && token==memoryRetry.value("memoryConfirmation").toString()) issue(memoryRetry);
}
void DaemonSession::serve(QString model, QString engine, int context) {
    if (model.isEmpty() || engine.isEmpty()) return;
    issue({{"op","start"},{"modelId",model},{"model",model},{"engine",engine},{"context",context},{"temporary",false}});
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
    if (generating() || pageActive) return false;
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
        if (selection()!=generation) {
            newChat();
            visionRejected = visionVerified = false;
        }
        selected = m;
        chatModel = m["model"].toString();
        setArchive(m["engine"].toString(),Ipc::archiveKey(m));
        chatRequest = QNetworkRequest(QUrl(QString("http://127.0.0.1:%1/v1/chat/completions").arg(endpoint)));
        chatRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        chatRequest.setTransferTimeout(120000);
        LaunchProfile::authorize(chatRequest,m);
        chatParameters = {{"temperature",m.value("temperature","auto")},{"ocr",m.value("ocr",false)},
                          {"replyLimit",qMin(m.value("replyLimit",4096).toInt(),m["context"].toInt())}};
        images = m.value("vision").toBool() && !visionRejected;
        ready = true;
        detail = "后台实例 · "+chatModel;
        capability = QString("端口 %1 · 上下文 %2 · %3").arg(endpoint).arg(m["context"].toInt()).arg(images?"支持图片":"文本对话");
        emit changed();
        emit servicesChanged();
        return true;
    }
    return false;
}
QNetworkReply *DaemonSession::recognize(const QString &prompt,const QByteArray &image) {
    return new Ocr::Reply(selected,prompt,image,this);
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

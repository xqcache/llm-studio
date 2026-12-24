#include "LocalInference.h"
#include "core/Data.h"
#include <QImageReader>
#include <QLocalSocket>
#include <QNetworkProxy>
#include <QNetworkReply>

LocalInference::LocalInference() {
    network.setProxy(QNetworkProxy::NoProxy);
    connect(&timer, &QTimer::timeout, this, &LocalInference::poll);
    status("正在检查推理服务");
    poll();
    timer.start(1500);
}

void LocalInference::select(int index) {
    if (index < 0 || index >= backends.size() || index == selected || !canSelect())
        return;
    if (probe) {
        probe->disconnect(this);
        probe->abort();
        probe->deleteLater();
        probe = nullptr;
    }
    selected = index;
    visionRejected = visionVerified = false;
    newChat();
    status("正在检查服务");
    poll();
}

void LocalInference::reload() {
    if (probe) {
        probe->disconnect(this);
        probe->abort();
        probe->deleteLater();
        probe = nullptr;
    }
    const auto id = backend().id;
    const auto tool = backend().tool;
    backends = LocalBackend::configured();
    selected = 0;
    for (int i = 0; i < backends.size(); ++i) {
        if (backends[i].tool != tool)
            continue;
        if (backends[selected].tool != tool)
            selected = i;
        if (backends[i].id == id) {
            selected = i;
            break;
        }
    }
    if (backend().id != id) {
        visionRejected = visionVerified = false;
        newChat();
    }
    status("正在检查服务");
    poll();
}

bool LocalInference::contact(bool stop) const {
    QLocalSocket socket;
    socket.connectToServer(backend().channel());
    if (socket.state() != QLocalSocket::ConnectedState && !socket.waitForConnected(40))
        return false;
    if (stop) {
        if (socket.write("stop\n") != 5)
            return false;
        if (socket.bytesToWrite() && !socket.waitForBytesWritten(80))
            return false;
    }
    return true;
}

void LocalInference::launch() {
    if (ready || !canSelect())
        return;
    if (const auto problem = backend().launchProblem(); !problem.isEmpty()) {
        emit launchFailed(problem);
        return;
    }
    // Keep the request pending through both probes so only a user launch reports a dialog.
    requested = true;
    status("正在检查现有服务");
    poll();
}

bool LocalInference::stop() {
    if (!managed || stopping || !contact(true))
        return false;
    cancel();
    stopping = true;
    requested = starting = false;
    transition.restart();
    status("正在停止由 ModelIsle 启动的服务");
    return true;
}

void LocalInference::status(QString reason, bool available, int context, bool vision) {
    ready = available;
    chatRequest = backend().request(backend().endpoint("chat/completions"), 0);
    setArchive(backend().tool,backend().id + "/" + backend().model);
    chatModel = backend().model;
    chatParameters = backend().parameters;
    chatParameters["ocr"] = Data::isXiaomiOcr(backend().entry);
    images = available && vision && backend().vision && !visionRejected;
    detail = std::move(reason);
    const auto &b = backend();
    capability = QString("配置 %1 token · %2").arg(b.context).arg(b.vision ? "要求图片输入" : "仅文本");
    if (context > 0)
        capability += QString("  |  API %1 token · %2").arg(context).arg(vision ? "报告了图片接口" : "未报告图片接口");
    emit changed();
}

void LocalInference::poll() {
    const auto &b = backend();
    if (!b.error.isEmpty()) {
        status(b.error);
        return;
    }
    if (b.model.isEmpty()) {
        status("请在启动参数中填写 " + b.name + " 的 API 模型 ID");
        return;
    }
    managed = contact();
    if (stopping && managed && transition.elapsed() < 5000)
        return;
    stopping = false;
    if (probe)
        return;
    if (!managed && b.localWorker() && backgroundPort && backgroundPort(b.api.port())) {
        requested = starting = false;
        if (ready) status("后台服务由共享实例管理");
        return;
    }
    const auto unavailable = [this](QString error, int context = 0, bool vision = false) {
        if (starting && (managed || transition.elapsed() < 5000) && transition.elapsed() < 300000) {
            if (backend().tool == "strata" && managed)
                status("正在准备 Strata 缓存并加载模型 · " + QString::number(transition.elapsed() / 1000) + " 秒，详见运行日志");
            else
                status("正在等待模型就绪 · " + error);
            return;
        }
        if (std::exchange(starting, false) && !managed) {
            QFile log(backend().log());
            if (log.open(QIODevice::ReadOnly)) {
                log.seek(qMax<qint64>(0, log.size() - 4096));
                const auto tail = QString::fromUtf8(log.readAll()).trimmed();
                const auto diagnostic = tail.lastIndexOf("ModelIsle: ");
                if (diagnostic >= 0)
                    error = tail.mid(diagnostic + 11).section('\n', 0, 0);
            }
        }
        const bool notify = std::exchange(requested, false);
        status(backend().api.toDisplayString() + " · " + error, false, context, vision);
        if (notify)
            emit launchFailed(detail + "\n\n请检查「启动参数」和「运行日志」。");
    };
    // Windows can take several seconds to report refusal on a recently closed loopback port.
    // A transfer timeout would hide that result and prevent a requested local restart.
    auto *health = network.get(b.request(b.health, b.localWorker() ? 6500 : 2500));
    probe = health;
    connect(health, &QNetworkReply::finished, this, [this, health, unavailable] {
        health->deleteLater();
        probe = nullptr;
        if (stopping)
            return;
        const bool tryLocal = requested && !starting;
        const auto data = QJsonDocument::fromJson(health->isOpen() ? health->readAll() : QByteArray()).object();
        if (health->error() != QNetworkReply::NoError ||
            health->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
            if (tryLocal && !managed && health->error() == QNetworkReply::ConnectionRefusedError) {
                starting = QProcess::startDetached(QCoreApplication::applicationFilePath(),
                                                  {"--local-service", backend().id}, LocalBackend::home());
                transition.start();
                visionRejected = visionVerified = false;
                if (starting)
                    status("正在启动 " + backend().name);
                else
                    unavailable("无法启动推理服务进程");
                return;
            }
            const auto problem = backend().launchProblem();
            if (health->error() == QNetworkReply::ConnectionRefusedError && !problem.isEmpty())
                unavailable(problem.section('\n', 0, 0));
            else
                unavailable("无法连接推理服务 · " + replyError(health, data));
            return;
        }
        const auto state = data.value("status").toString();
        const bool loaded = backend().tool == "llama" ? data.contains("default_generation_settings") :
                            (state == "ok" || state == "ready") && data.value("loaded").toBool();
        if (!loaded) {
            unavailable("服务响应，但模型尚未就绪");
            return;
        }
        // The model list checks authorization, resolves aliases, and gives the model-specific capabilities.
        auto *list = network.get(backend().request(backend().endpoint("models"), 2500));
        probe = list;
        connect(list, &QNetworkReply::finished, this, [this, list, data, unavailable] {
            list->deleteLater();
            probe = nullptr;
            if (stopping)
                return;
            const auto doc = QJsonDocument::fromJson(list->isOpen() ? list->readAll() : QByteArray()).object();
            if (list->error() != QNetworkReply::NoError ||
                list->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
                unavailable("无法读取模型列表 · " + replyError(list, doc));
                return;
            }
            const auto &b = backend();
            starting = false;
            for (const auto &entry : doc.value("data").toArray()) {
                const auto model = entry.toObject();
                if (model.value("id").toString() != b.model)
                    continue;
                const bool llama = b.tool == "llama";
                if (!llama && model.value("status").toObject().value("value") != "loaded") {
                    unavailable("配置的模型未加载 · " + b.model);
                    return;
                }
                const int context = llama ? data["default_generation_settings"].toObject()["n_ctx"].toInt() :
                                    qMin(data.value("max_context").toInt(), model.value("context_length").toInt());
                const bool pictures = llama ? data["modalities"].toObject()["vision"].toBool() : data["images"].toBool();
                const bool vision = !b.textOnly() && pictures &&
                                    model.value("architecture").toObject().value("input_modalities").toArray().contains("image");
                if (context < b.context || (b.vision && !vision)) {
                    const auto reason = context < b.context
                        ? QString("要求 %1 token，服务报告 %2 token").arg(b.context).arg(context)
                        : QString("已要求图片输入，服务未报告图片能力");
                    unavailable("服务能力与配置不符 · " + reason, context, vision);
                    return;
                }
                requested = false;
                status(QString(managed ? "服务已就绪" : "已连接现有服务") + " · " + b.api.toDisplayString(),
                       true, context, vision);
                return;
            }
            unavailable("服务未公布模型 " + b.model);
        });
    });
}

#include "LocalInference.h"
#include <QImageReader>
#include <QLocalSocket>
#include <QNetworkProxy>
#include <QNetworkReply>

namespace {
QString replyError(QNetworkReply *reply, const QJsonObject &body = {}) {
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto error = body.value("error").toObject().value("message").toString();
    if (code == 401 || code == 403)
        return QString("API 认证失败（HTTP %1）").arg(code);
    if (code >= 300)
        return QString("HTTP %1 · %2").arg(code).arg(error.isEmpty() ? reply->errorString() : error);
    return error.isEmpty() ? reply->errorString() : error;
}
}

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
    clear();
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
        clear();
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
    status("正在停止由 LLM Studio 启动的服务");
    return true;
}

void LocalInference::status(QString reason, bool available, int context, bool vision) {
    ready = available;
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
                const auto diagnostic = tail.lastIndexOf("LLM Studio: ");
                if (diagnostic >= 0)
                    error = tail.mid(diagnostic + 12).section('\n', 0, 0);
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

bool LocalInference::send(QString prompt, QUrl attachment) {
    if (generating() || (prompt.trimmed().isEmpty() && attachment.isEmpty()))
        return false;
    const auto reject = [this](QString reason) {
        result = std::move(reason);
        emit responseChanged();
        return false;
    };
    if (!ready)
        return reject(detail);
    QJsonValue content = prompt;
    QString imageName;
    if (!attachment.isEmpty()) {
        if (!images)
            return reject("当前模型未确认支持图片输入");
        QFile file(attachment.toLocalFile());
        if (!attachment.isLocalFile() || !file.open(QIODevice::ReadOnly) || file.size() > 16 * 1024 * 1024)
            return reject("无法读取图片，请选择不超过 16 MiB 的本机 PNG 或 JPEG");
        QImageReader reader(&file);
        const auto format = reader.format();
        if (!reader.canRead() || (format != "png" && format != "jpeg"))
            return reject("请选择有效的 PNG 或 JPEG 图片");
        file.seek(0);
        const auto url = "data:image/" + format + ";base64," + file.readAll().toBase64();
        imageName = QFileInfo(file).fileName();
        content = QJsonArray{QJsonObject{{"type", "text"}, {"text", prompt}},
                             QJsonObject{{"type", "image_url"}, {"image_url", QJsonObject{{"url", QString::fromLatin1(url)}}}}};
    }
    turn = {{"role", "user"}, {"content", content}};
    auto messages = conversation;
    messages.append(turn);
    if (completed)
        transcript += "你\n" + question + "\n\n回答\n" + answer + "\n\n";
    completed = false;
    question = prompt.size() > 4000 ? prompt.left(4000) + "\n…（仅缩略显示输入）" : prompt;
    imageTurn = !imageName.isEmpty();
    if (imageTurn)
        question += "\n[" + imageName + "]";
    answer.clear();
    reasoning.clear();
    result = "等待模型输出";
    pending.clear();
    done = false;
    const auto &b = backend();
    auto request = b.request(b.endpoint("chat/completions"), 0);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("Accept", "text/event-stream");
    QJsonObject payload{{"model", b.model}, {"messages", messages}, {"stream", true}, {"max_tokens", b.parameters.value("replyLimit").toInt()},
                              {"stream_options", QJsonObject{{"include_usage", true}}}};
    if (b.parameters.value("temperature") != "auto")
        payload["temperature"] = b.parameters.value("temperature").toDouble();
    auto *reply = network.post(request, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    stream = reply;
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] { consume(reply); });
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        consume(reply);
        if (reply->error() != QNetworkReply::NoError ||
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
            const auto body = reply->isOpen() ? reply->readAll() : QByteArray();
            const auto error = replyError(reply, QJsonDocument::fromJson(body).object());
            result = "生成失败 · " + error;
            visionResult(error);
        } else if (!done && !result.startsWith("生成失败")) {
            result = "生成中断 · 服务未发送结束事件";
        } else if (done && !result.startsWith("生成失败")) {
            conversation.append(turn);
            conversation.append(QJsonObject{{"role", "assistant"}, {"content", answer}});
            completed = true;
            if (result == "正在生成" || result == "等待模型输出")
                result = "生成完成";
            if (imageTurn && !answer.isEmpty()) {
                visionVerified = true;
                emit changed();
            }
        }
        stream = nullptr;
        turn = {};
        reply->deleteLater();
        emit responseChanged();
    });
    emit responseChanged();
    return true;
}

void LocalInference::consume(QNetworkReply *reply) {
    if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
        return;
    pending += reply->readAll();
    qsizetype offset = 0, end;
    while ((end = pending.indexOf('\n', offset)) >= 0) {
        const auto line = pending.mid(offset, end - offset).trimmed();
        offset = end + 1;
        if (!line.startsWith("data:"))
            continue;
        const auto data = line.mid(5).trimmed();
        if (data == "[DONE]") {
            done = true;
            continue;
        }
        const auto event = QJsonDocument::fromJson(data).object();
        if (event.contains("error")) {
            const auto error = event.value("error").toObject().value("message").toString();
            result = "生成失败 · " + error;
            visionResult(error);
            continue;
        }
        const auto choices = event.value("choices").toArray();
        if (!choices.isEmpty()) {
            const auto choice = choices.first().toObject();
            const auto delta = choice.value("delta").toObject();
            answer += delta.value("content").toString();
            reasoning += delta.value("reasoning_content").toString();
            if (!result.startsWith("生成失败")) {
                result = choice.value("finish_reason") == "length" ? "已达到输出上限" : "正在生成";
            }
        }
        const int promptTokens = event.value("usage").toObject().value("prompt_tokens").toInt();
        if (promptTokens > 0 && !result.startsWith("生成失败"))
            result = (result == "已达到输出上限" ? result : QString("生成完成")) +
                     QString(" · 输入 %1 token").arg(promptTokens);
    }
    pending.remove(0, offset);
    if (offset > 0)
        emit responseChanged();
}

void LocalInference::visionResult(QString error) {
    if (imageTurn && error.contains("does not read pictures", Qt::CaseInsensitive)) {
        visionRejected = true;
        visionVerified = false;
        images = false;
        emit changed();
    }
}

void LocalInference::cancel() {
    if (!stream)
        return;
    auto *reply = std::exchange(stream, nullptr);
    reply->disconnect(this);
    reply->abort();
    reply->deleteLater();
    turn = {};
    pending.clear();
    result = "已取消生成";
    emit responseChanged();
}

void LocalInference::clear() {
    if (generating())
        return;
    conversation = {};
    transcript.clear();
    completed = false;
    question.clear();
    answer.clear();
    reasoning.clear();
    result.clear();
    emit responseChanged();
}

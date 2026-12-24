#include "ChatSession.h"
#include "daemon/Ocr.h"
#include "core/History.h"
#include <QImageReader>
#include <QGuiApplication>
#include <QClipboard>
#include <QImage>
#include <QTextDocument>
#include <utility>

namespace {
// Responses may contain untrusted Markdown. Never fetch local or remote images.
class ChatDocument final : public QTextDocument {
    QVariant loadResource(int, const QUrl &) override { return {}; }
};

QString messageHtml(const QString &label, const QString &text, bool markdown) {
    if (text.isEmpty()) return {};
    const auto heading = "<p style='margin-top:12px'><b>" + label + "</b></p>";
    if (!markdown)
        return heading + "<p style='white-space:pre-wrap'>" + text.toHtmlEscaped().replace("\n","<br>") + "</p>";
    ChatDocument doc;
    doc.setMarkdown(text, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
    auto html = doc.toHtml();
    const auto start = html.indexOf('>',html.indexOf("<body")) + 1;
    html = html.mid(start,html.lastIndexOf("</body>") - start);
    static const QRegularExpression image("<img\\b[^>]*>");
    html.replace(image, "[图片]");
    return heading + html;
}
}

void ChatSession::appendHistory(bool assistant, const QString &text) {
    transcript += (assistant ? "回答\n" : "你\n") + text + "\n\n";
    unrendered.append({assistant,text});
}

QString ChatSession::renderedChat() {
    for (const auto &[assistant,text] : std::as_const(unrendered))
        renderedHistory += messageHtml(assistant ? "回答" : "你",text,assistant);
    unrendered.clear();
    return renderedHistory + messageHtml("你",question,false) +
           messageHtml("推理",reasoning,false) + messageHtml("回答",answer,true);
}

static constexpr int imageLimit = 16 * 1024 * 1024;
static const QUrl pasteUrl("clipboard:/image.png");

bool ChatSession::pasteImage() {
    const auto *data = QGuiApplication::clipboard()->mimeData();
    return data && attachMimeImage(*data);
}

bool ChatSession::attachMimeImage(const QMimeData &data) {
    QUrl local;
    if (data.hasUrls()) {
        const auto urls = data.urls();
        if (urls.size() == 1 && urls.first().isLocalFile() &&
            urls.first().fileName().contains(QRegularExpression("(?i)[.](png|jpe?g)$")))
            local = urls.first();
    }
    if (local.isEmpty() && !data.hasImage()) return false;
    auto reject = [this](const QString &reason) {
        result = reason;
        emit responseChanged();
        return true;
    };
    if (generating()) return reject("请等当前回答完成后再粘贴图片");
    if (!images) return reject("当前模型未确认支持图片输入");
    if (!local.isEmpty()) {
        const QFileInfo file(local.toLocalFile());
        if (!file.isFile() || !file.isReadable() || file.size() > imageLimit)
            return reject("请选择不超过 16 MiB 的本机 PNG 或 JPEG");
        discardPaste();
        emit imagePasted(local,local);
        return true;
    }
    const auto image = qvariant_cast<QImage>(data.imageData());
    if (image.isNull()) return reject("无法读取剪贴板图片");
    auto encode = [](const QImage &img) {
        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        return img.save(&buffer,"PNG") ? buffer.data() : QByteArray{};
    };
    const auto png = encode(image);
    if (png.isEmpty() || png.size() > imageLimit)
        return reject("无法添加图片，请缩小后重试（PNG 最大 16 MiB）");
    pastedPng = png;
    const auto thumb = encode(image.scaled(144,96,Qt::KeepAspectRatio,Qt::SmoothTransformation));
    emit imagePasted(pasteUrl,QUrl::fromEncoded("data:image/png;base64," + thumb.toBase64()));
    return true;
}

QString ChatSession::replyError(QNetworkReply *reply, const QJsonObject &body) {
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto error = body.value("error").toObject().value("message").toString();
    if (code == 401 || code == 403)
        return QString("API 认证失败（HTTP %1）").arg(code);
    if (code >= 300)
        return QString("HTTP %1 · %2").arg(code).arg(error.isEmpty() ? reply->errorString() : error);
    return error.isEmpty() ? reply->errorString() : error;
}

QNetworkReply *ChatSession::recognize(const QString &prompt,const QByteArray &image) {
    auto request=chatRequest;
    request.setTransferTimeout(300000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    request.setHeader(QNetworkRequest::ContentTypeHeader,"application/json");
    return network.post(request,Ocr::payload(chatModel,chatParameters.value("replyLimit",4096).toInt(),prompt,image));
}

bool ChatSession::send(QString prompt, QUrl attachment) {
    if (generating() || (prompt.trimmed().isEmpty() && attachment.isEmpty()))
        return false;
    const auto reject = [this](QString reason) {
        result = std::move(reason);
        emit responseChanged();
        return false;
    };
    if (!ready)
        return reject(detail);
    const bool ocr = chatParameters.value("ocr").toBool();
    if (ocr && !attachment.isEmpty() && prompt.trimmed().isEmpty())
        prompt = "Extract the main content in reading order as Markdown. Preserve the original language. "
                 "Ignore headers and footers. Use OTSL for tables and LaTeX for formulas.";
    QJsonValue content = prompt;
    QString imageName;
    if (!attachment.isEmpty()) {
        if (!images)
            return reject("当前模型未确认支持图片输入");
        QByteArray bytes, format;
        if (attachment == pasteUrl) {
            if (pastedPng.isEmpty()) return reject("请重新粘贴图片");
            bytes = pastedPng;
            format = "png";
            imageName = "粘贴的图片.png";
        } else {
            QFile file(attachment.toLocalFile());
            if (!attachment.isLocalFile() || !file.open(QIODevice::ReadOnly) || file.size() > imageLimit)
                return reject("无法读取图片，请选择不超过 16 MiB 的本机 PNG 或 JPEG");
            QImageReader reader(&file);
            format = reader.format();
            if (!reader.canRead() || (format != "png" && format != "jpeg"))
                return reject("请选择有效的 PNG 或 JPEG 图片");
            file.seek(0);
            bytes = file.readAll();
            imageName = QFileInfo(file).fileName();
        }
        const auto url = "data:image/" + format + ";base64," + bytes.toBase64();
        content = QJsonArray{QJsonObject{{"type", "text"}, {"text", prompt}},
                             QJsonObject{{"type", "image_url"}, {"image_url", QJsonObject{{"url", QString::fromLatin1(url)}}}}};
    }
    turn = {{"role", "user"}, {"content", content}};
    auto messages = ocr && !attachment.isEmpty() ? QJsonArray{} : conversation;
    messages.append(turn);
    if (completed) {
        appendHistory(false,question);
        appendHistory(true,answer);
    }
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
    auto request = chatRequest;
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("Accept", "text/event-stream");
    QJsonObject payload{{"model", chatModel}, {"messages", messages}, {"stream", true}, {"max_tokens", chatParameters.value("replyLimit").toInt()},
                              {"stream_options", QJsonObject{{"include_usage", true}}}};
    if (chatParameters.value("temperature") != "auto")
        payload["temperature"] = chatParameters.value("temperature").toDouble();
    if (ocr)
        payload["chat_template_kwargs"] = QJsonObject{{"enable_thinking", false}};
    const auto body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    discardPaste();
    if (pageActive) {
        result = "等待本页识别完成";
        queuedChat = [this,request,body] { postChat(request,body); };
        emit responseChanged();
    } else postChat(request,body);
    return true;
}

void ChatSession::postChat(QNetworkRequest request, QByteArray body) {
    result = "等待模型输出";
    auto *reply = network.post(request, body);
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
            if (imageTurn && chatParameters.value("ocr").toBool())
                conversation = {};
            conversation.append(turn);
            conversation.append(QJsonObject{{"role", "assistant"}, {"content", answer}});
            completed = true;
            if (result == "正在生成" || result == "等待模型输出")
                result = "生成完成";
            if (!archiveModel.isEmpty()) {
                const auto text = imageTurn ? turn.value("content").toArray().first().toObject()
                    .value("text").toString() + "\n[图片未保存]" : turn.value("content").toString();
                if (History::append(archiveEngine,archiveModel,activeChat,text,answer,imageTurn)) {
                    archives = History::chats(archiveEngine,archiveModel);
                    emit archivesChanged();
                } else result += " · 对话未保存";
            }
        }
        stream = nullptr;
        turn = {};
        reply->deleteLater();
        emit responseChanged();
    });
    emit responseChanged();
}

void ChatSession::consume(QNetworkReply *reply) {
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
            reasoning += delta.value("reasoning_content").toString(delta.value("reasoning").toString());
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

void ChatSession::visionResult(QString error) {
    if (imageTurn && error.contains("does not read pictures", Qt::CaseInsensitive)) {
        visionRejected = true;
        visionVerified = false;
        images = false;
        emit changed();
    }
}

void ChatSession::cancel() {
    if (queuedChat) {
        queuedChat = {};
        turn = {};
        result = "已取消生成";
        emit responseChanged();
        return;
    }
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

void ChatSession::clear() {
    if (generating())
        return;
    if (!activeChat.isEmpty() && !History::erase(activeChat)) {
        result = "删除历史失败";
        emit responseChanged();
        return;
    }
    archives = History::chats(archiveEngine,archiveModel);
    newChat();
}

void ChatSession::setArchive(const QString &engine, const QString &model) {
    if (archiveEngine==engine && archiveModel==model) return;
    cancel();
    archiveEngine=engine;
    archiveModel=model;
    archives=model.isEmpty() ? QVariantList{} : History::chats(engine,model);
    newChat();
}

void ChatSession::openChat(int index) {
    if (generating() || index<0 || index>=archives.size()) return;
    const auto id=archives.at(index).toMap().value("id").toString();
    const auto rows=History::messages(id);
    if (rows.isEmpty()) return;
    newChat();
    activeChat=id;
    for (const auto &row : rows) {
        auto m=row.toMap();
        auto role=m.value("role").toString(), text=m.value("content").toString();
        appendHistory(role=="assistant",text);
        conversation.append(QJsonObject{{"role",role},{"content",text}});
    }
    result="已恢复文字记录";
    emit archivesChanged();
    emit responseChanged();
}

void ChatSession::newChat() {
    if (generating()) return;
    discardPaste();
    emit resetComposer();
    activeChat.clear();
    emit archivesChanged();
    conversation = {};
    transcript.clear();
    unrendered.clear();
    renderedHistory.clear();
    completed = false;
    question.clear();
    answer.clear();
    reasoning.clear();
    result.clear();
    emit responseChanged();
}

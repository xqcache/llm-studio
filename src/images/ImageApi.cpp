#include "Pictures.h"
using namespace Data;
void Pictures::listen(bool start, int portNumber, bool lan, QString key) {
    if (remote) {
        remote({{"action",start?"start":"stop"},{"port",portNumber},{"lan",lan},{"key",key}});
        return;
    }
    if (!start) {
        api.close();
        token.clear();
        for (auto sock : api.findChildren<QTcpSocket *>())
            sock->abort();
        emit changed();
        return;
    }
    if (listening() || blocked())
        return;
    if (portNumber < 1024 || portNumber > 65535 || (lan && key.trimmed().size() < 16)) {
        emit message("请选择 1024–65535 端口，局域网密钥至少 16 位");
        return;
    }
    if (!api.listen(lan ? QHostAddress::AnyIPv4 : QHostAddress::LocalHost, portNumber)) {
        emit message("图片服务无法启动 · " + api.errorString());
        return;
    }
    token = lan ? key.trimmed() : QString();
    auto opts = settings;
    opts["port"] = portNumber;
    opts["lan"] = lan;
    configure(opts);
    emit changed();
}
void Pictures::respond(QTcpSocket *sock, int code, const Map &body) {
    const auto data = json(body);
    sock->write("HTTP/1.1 " + QByteArray::number(code) + (code == 200 ? " OK" : " Error") +
                "\r\nContent-Type: application/json\r\nConnection: close\r\nCache-Control: "
                "no-store\r\nContent-Length: " +
                QByteArray::number(data.size()) + "\r\n\r\n" + data);
    sock->disconnectFromHost();
}
void Pictures::accept() {
    while (auto sock = api.nextPendingConnection()) {
        if (api.findChildren<QTcpSocket *>().size() > 32) {
            sock->abort();
            sock->deleteLater();
            continue;
        }
        sock->setReadBufferSize(65536);
        connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
        QTimer::singleShot(12000, sock, [sock] {
            if (!sock->property("sent").toBool())
                sock->abort();
        });
        connect(sock, &QTcpSocket::readyRead, this, [this, sock] {
            if (sock->property("sent").toBool())
                return;
            auto data = sock->peek(65536);
            int end = data.indexOf("\r\n\r\n");
            if (end > 8192 || data.size() >= 65536) {
                sock->abort();
                return;
            }
            if (end < 0)
                return;
            auto headers = data.left(end).toLower().split('\n');
            int size = -1;
            for (auto h : headers) {
                if (h.startsWith("transfer-encoding:")) {
                    sock->abort();
                    return;
                }
                if (!h.startsWith("content-length:"))
                    continue;
                bool ok = false;
                auto n = h.mid(15).trimmed().toInt(&ok);
                if (!ok || size != -1 || n <= 0 || n > 49152) {
                    sock->abort();
                    return;
                }
                size = n;
            }
            if (size < 0) {
                sock->abort();
                return;
            }
            if (data.size() < end + 4 + size)
                return;
            sock->setProperty("sent", true);
            receive(sock, sock->read(end + 4 + size));
        });
    }
}
void Pictures::receive(QTcpSocket *sock, QByteArray data) {
    auto reject = [&](int status, QString msg) { respond(sock, status, {{"error", Map{{"message", msg}}}}); };
    int end = data.indexOf("\r\n\r\n");
    auto lines = data.left(end).split('\n');
    if (!lines.takeFirst().startsWith("POST /v1/images/generations HTTP/1."))
        return reject(404, "unknown endpoint");
    QByteArray auth, host, content;
    for (auto line : lines) {
        auto key = line.left(line.indexOf(':')).trimmed().toLower();
        auto value = line.mid(line.indexOf(':') + 1).trimmed();
        if (key == "origin")
            return reject(403, "browser origins disabled");
        if (key == "authorization")
            auth = value;
        if (key == "host")
            host = value.split(':').first();
        if (key == "content-type")
            content = value.split(';').first().toLower();
    }
    if (token.isEmpty() ? (host != "localhost" && host != "127.0.0.1") : (auth != "Bearer " + token.toUtf8()))
        return reject(401, "unauthorized");
    if (content != "application/json")
        return reject(415, "use application/json");
#ifdef STUDIO_HEADLESS
    settings=read("config/pictures.json");
    profiles=settings.take("profiles").toList();
#endif
    auto obj = QJsonDocument::fromJson(data.mid(end + 4)).object();
    auto name = obj.value("model").toString();
    auto m = profile(settings.value("selected").toString());
    if (!name.isEmpty()) {
        m.clear();
        for (auto v : profiles)
            if (v.toMap()["name"] == name || idOf(v.toMap()) == name) {
                m = v.toMap();
                break;
            }
    }
    if (m.isEmpty())
        return reject(400, "unknown image profile");
    auto size = obj.value("size").toString("1024x1024").split('x');
    if (size.size() != 2 || obj.value("n").toInt(1) != 1 ||
        obj.value("response_format").toString("b64_json") != "b64_json")
        return reject(400, "use WIDTHxHEIGHT, n=1, b64_json");
    QString key = id();
    Map job{{"id", key},
            {"client", true},
            {"profile", idOf(m)},
            {"prompt", obj.value("prompt").toString()},
            {"width", size.first().toInt()},
            {"height", size.last().toInt()},
            {"seed", obj.value("seed").toInt(-1)},
            {"steps", m.value("steps", 25)},
            {"cfg", m.value("cfg", 4)}};
    if (!warning(job).isEmpty())
        return reject(409, "insufficient memory estimate, review in Studio");
    clients[key] = sock;
    if (!submit(job, 1)) {
        clients.remove(key);
        reject(400, "invalid parameters or engine unavailable");
    }
}
void Pictures::optimize(QString prompt) {
    if (parent()->property("state") != "running" || prompt.trimmed().isEmpty()) {
        emit message("请先启动语言服务并输入提示词");
        return;
    }
    auto cfg = parent()->property("profile").toMap();
    auto alias = cfg.value("modelId", parent()->property("current").toMap().value("alias"));
    QUrl base(parent()->property("apiAddress").toString() + "/chat/completions");
    if (base.host() != "127.0.0.1" && base.host() != "localhost") {
        emit message("仅支持本机语言服务");
        return;
    }
    QNetworkRequest req(base);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    if (cfg.value("engine") == "splash" && qEnvironmentVariableIsSet("SPLASH_API_KEY"))
        req.setRawHeader("Authorization", "Bearer " + qgetenv("SPLASH_API_KEY"));
    polish(prompt,req,alias.toString());
}
void Pictures::polish(QString prompt, QNetworkRequest req, QString alias) {
    req.setTransferTimeout(120000);
    auto reply = loopback.post(
        req, json(Map{{"model", alias},
                      {"stream", false},
                      {"max_tokens", 1024},
                      {"messages",
                       List{Map{{"role", "system"},
                                {"content",
                                 "将输入优化成生图提示词，保持原语言和主体，补充光线与构图，仅返回提示词。"}},
                            Map{{"role", "user"}, {"content", prompt}}}}}));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        auto choices = QJsonDocument::fromJson(reply->readAll()).object().value("choices").toArray();
        auto result =
            choices.isEmpty()
                ? QString()
                : choices.first().toObject().value("message").toObject().value("content").toString();
        if (result.isEmpty())
            emit message("优化失败，请检查语言服务");
        else
            emit optimized(result);
    });
}

#ifdef STUDIO_HEADLESS
void Pictures::optimizeManaged(QString,QString) {}
#endif

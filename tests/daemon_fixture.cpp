// Test-only loopback worker. Never opens a model or contacts external services.
#include <QtCore>
#include <QtNetwork>

int main(int argc, char **argv) {
    QCoreApplication app(argc,argv);
    const auto args = app.arguments();
    auto option = [&](QString name) { return args.value(args.indexOf(name)+1); };
    const auto alias = option("--alias");
    QTcpServer server;
    server.setProxy(QNetworkProxy::NoProxy);
    const bool image=args.contains("--listen-port");
    const auto secret=image ? option("--api-key") : QString();
    if (option(image?"--listen-ip":"--host")!="127.0.0.1" ||
        !server.listen(QHostAddress::LocalHost,option(image?"--listen-port":"--port").toUShort())) return 1;
    qInfo() << "Fixture listening";
    QObject::connect(&server,&QTcpServer::newConnection,&server,[&] {
        while (auto *s = server.nextPendingConnection()) {
            QObject::connect(s,&QTcpSocket::disconnected,s,&QObject::deleteLater);
            auto receive = [s,alias,secret] {
                const auto raw = s->peek(2*1024*1024);
                const auto pos = raw.indexOf("\r\n\r\n");
                if (pos<0 || s->property("answered").toBool()) return;
                int length = 0;
                for (auto line : raw.left(pos).toLower().split('\n'))
                    if (line.startsWith("content-length:")) length = line.mid(15).trimmed().toInt();
                if (raw.size()<pos+4+length) return;
                s->setProperty("answered",true);
                s->readAll();
                QByteArray type("application/json"), response;
                if (!secret.isEmpty()) {
                    const bool edit=raw.startsWith("POST /sdapi/v1/img2img ");
                    auto request=QJsonDocument::fromJson(raw.mid(pos+4)).object();
                    if ((!edit && !raw.startsWith("POST /sdapi/v1/txt2img ")) ||
                        !raw.contains("Bearer "+secret.toUtf8()) ||
                        edit!=!request["init_images"].toArray().isEmpty()) return s->abort();
                    if (request["prompt"]=="slow") QThread::msleep(2000);
                    if (request["prompt"]=="fail") response="{}";
                    else response=R"({"images":["iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII="]})";
                } else if (raw.startsWith("GET /v1/models ")) {
                    qInfo() << "Health probe";
                    response = QJsonDocument(QJsonObject{{"data",QJsonArray{QJsonObject{{"id",alias}}}}}).toJson();
                } else if (raw.startsWith("GET /metrics ")) {
                    type = "text/plain";
                    response = "llamacpp:prompt_tokens_total 12\nllamacpp:tokens_predicted_total 24\n"
                               "llamacpp:tokens_predicted_seconds_total 2\nllamacpp:prompt_seconds_total 1\n";
                } else if (raw.startsWith("POST /v1/chat/completions ")) {
                    qInfo() << "Chat request";
                    auto request = QJsonDocument::fromJson(raw.mid(pos+4)).object();
                    if (request["model"].toString()!=alias) return s->abort();
                    auto content=request["messages"].toArray().last().toObject()["content"];
                    if (content.isArray() && request["stream"]==false) {
                        auto url=content.toArray().at(1).toObject()["image_url"].toObject()["url"].toString();
                        if (!url.startsWith("data:image/") || !url.contains(";base64,")) return s->abort();
                        response=R"({"choices":[{"message":{"content":"# Page"},"finish_reason":"stop"}]})";
                    } else if (request["stream"]==false) {
                        response=R"({"choices":[{"message":{"content":"polished"}}]})";
                    } else {
                        QJsonObject delta{{"content",content.toString()}};
                        QJsonObject payload{{"choices",QJsonArray{QJsonObject{{"delta",delta}}}}};
                        type = "text/event-stream";
                        response = "data: "+QJsonDocument(payload).toJson(QJsonDocument::Compact)+"\n\ndata: [DONE]\n\n";
                    }
                } else return s->abort();
                s->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: "+type+
                         "\r\nContent-Length: "+QByteArray::number(response.size())+"\r\n\r\n"+response);
                s->disconnectFromHost();
            };
            QObject::connect(s,&QTcpSocket::readyRead,s,receive);
            receive();
        }
    });
    QTimer::singleShot(55000,&app,&QCoreApplication::quit);
    return app.exec();
}

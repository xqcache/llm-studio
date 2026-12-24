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
    if (option("--host")!="127.0.0.1" || !server.listen(QHostAddress::LocalHost,option("--port").toUShort())) return 1;
    qInfo() << "Fixture listening";
    QObject::connect(&server,&QTcpServer::newConnection,&server,[&] {
        while (auto *s = server.nextPendingConnection()) {
            QObject::connect(s,&QTcpSocket::disconnected,s,&QObject::deleteLater);
            auto receive = [s,alias] {
                const auto raw = s->peek(65536);
                const auto pos = raw.indexOf("\r\n\r\n");
                if (pos<0 || s->property("answered").toBool()) return;
                int length = 0;
                for (auto line : raw.left(pos).toLower().split('\n'))
                    if (line.startsWith("content-length:")) length = line.mid(15).trimmed().toInt();
                if (raw.size()<pos+4+length) return;
                s->setProperty("answered",true);
                s->readAll();
                QByteArray type("application/json"), response;
                if (raw.startsWith("GET /v1/models ")) {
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
                    auto prompt = request["messages"].toArray().last().toObject()["content"].toString();
                    QJsonObject delta{{"content",prompt}};
                    QJsonObject payload{{"choices",QJsonArray{QJsonObject{{"delta",delta}}}}};
                    type = "text/event-stream";
                    response = "data: "+QJsonDocument(payload).toJson(QJsonDocument::Compact)+"\n\ndata: [DONE]\n\n";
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

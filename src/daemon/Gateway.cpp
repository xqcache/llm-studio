#include "Gateway.h"
#include "engine/LaunchProfile.h"
using namespace Data;
namespace {
constexpr int headersLimit = 16384, bodyLimit = 2*1024*1024;
void respond(QTcpSocket *s, int status, const QJsonObject &obj) {
    s->setProperty("handled",true);
    const auto data = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    s->write("HTTP/1.1 "+QByteArray::number(status)+(status==200 ? " OK" : " Error")+
             "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "+
             QByteArray::number(data.size())+"\r\n\r\n"+data);
    s->disconnectFromHost();
}
void reject(QTcpSocket *s, int code, const QString &reason) {
    respond(s,code,{{"error",QJsonObject{{"code",code},{"message",reason}}}});
}
}
Gateway::Gateway(Instances &owner) : instances(owner) {
    server.setProxy(QNetworkProxy::NoProxy);
    upstream.setProxy(QNetworkProxy::NoProxy);
    upstream.setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
    connect(&server,&QTcpServer::newConnection,this,[this] {
        while (auto *s = server.nextPendingConnection()) {
            connect(s,&QTcpSocket::disconnected,s,&QObject::deleteLater);
            if (connections.size()>=16) { s->abort(); continue; }
            connections.insert(s);
            connect(s,&QTcpSocket::disconnected,this,[this,s]{ connections.remove(s); });
            s->setReadBufferSize(headersLimit+bodyLimit+1);
            QTimer::singleShot(10000,s,[s]{ if (!s->property("handled").toBool()) s->abort(); });
            connect(s,&QTcpSocket::readyRead,this,[this,s]{ receive(s); });
            receive(s);
        }
    });
}

Map Gateway::command(const Map &req) {
    const auto action = req.value("action").toString();
    if (action=="start") {
        const int port = req.value("port",11435).toInt();
        if (port<1024 || port>65535) return Ipc::error(2,"Invalid port");
        if (running() && server.serverPort()!=port) return Ipc::error(3,"Gateway already active");
        if (!running() && !server.listen(QHostAddress::LocalHost,quint16(port)))
            return Ipc::error(3,"Gateway port unavailable");
    } else if (action=="stop") {
        server.close();
        for (auto *s : connections.values()) s->abort();
    } else if (action!="status") return Ipc::error(2,"Invalid gateway action");
    return {{"running",running()},{"port",running()?int(server.serverPort()):0}};
}

// A deliberately small HTTP subset: one request per connection, no upgrades,
// no CORS, no forwarding of headers, credentials or user-supplied URLs.
void Gateway::receive(QTcpSocket *s) {
    if (s->property("handled").toBool()) return;
    const auto header = s->peek(headersLimit);
    const auto end = header.indexOf("\r\n\r\n");
    if (end<0) {
        if (header.size()>=headersLimit) reject(s,431,"Headers too large");
        return;
    }
    auto lines = header.left(end).split('\n');
    const auto request = lines.takeFirst().trimmed().split(' ');
    if (request.size()!=3 || request.last()!="HTTP/1.1") return reject(s,400,"Expected HTTP/1.1");
    QMap<QByteArray,QByteArray> fields;
    for (auto line : lines) {
        const auto i = line.indexOf(':');
        const auto key = line.left(i).trimmed().toLower();
        if (i<=0 || fields.contains(key)) return reject(s,400,"Invalid headers");
        fields[key] = line.mid(i+1).trimmed();
    }
    const auto host = fields["host"].toLower();
    const auto suffix = ":"+QByteArray::number(server.serverPort());
    if ((host!="127.0.0.1"+suffix && host!="localhost"+suffix) || fields.contains("origin"))
        return reject(s,403,"Loopback clients only");
    if (fields.contains("transfer-encoding") || fields.contains("expect"))
        return reject(s,400,"Send Content-Length");
    if (request[0]=="GET" && request[1]=="/health") return respond(s,200,{{"status","ok"}});
    if (request[0]=="GET" && request[1]=="/v1/models") {
        QJsonArray models;
        for (const auto &v : instances.list()) {
            const auto m = v.toMap();
            if (m["state"]=="ready")
                models.append(QJsonObject{{"id",idOf(m)},{"object","model"},{"alias",m["model"].toString()}});
        }
        return respond(s,200,{{"object","list"},{"data",models}});
    }
    if (request[0]!="POST" || request[1]!="/v1/chat/completions") return reject(s,404,"Unknown route");
    if (fields["content-type"].split(';').first().trimmed().toLower()!="application/json")
        return reject(s,415,"Expected JSON");
    bool ok;
    const int size = fields["content-length"].toInt(&ok);
    if (!ok || size<=0 || size>bodyLimit) return reject(s,400,"Invalid content length");
    if (s->bytesAvailable()<end+4+size) return;
    s->setProperty("handled",true);
    s->read(end+4);
    route(s,s->read(size));
}

void Gateway::route(QTcpSocket *s, const QByteArray &body) {
    auto input = QJsonDocument::fromJson(body).object();
    const auto model = input["model"].toString();
    if (model.isEmpty() || input["messages"].toArray().isEmpty()) return reject(s,400,"Specify model and messages");
    for (const auto &message : input["messages"].toArray())
        if (!message.toObject()["content"].isString()) return reject(s,400,"Text messages only");
    Map selected;
    for (const auto &v : instances.list()) {
        const auto m = v.toMap();
        if (idOf(m)!=model && m["model"]!=model && m["modelId"]!=model) continue;
        if (!selected.isEmpty()) return reject(s,409,"Use a unique instance ID");
        selected = m;
    }
    if (selected.isEmpty()) return reject(s,404,"Unknown instance");
    if (selected["state"]!="ready") return reject(s,503,"Instance not ready");
    const auto id = idOf(selected);
    auto touch = [this,id]{instances.command({{"op","touch"},{"id",id}});};
    touch();
    if (selected.value("protected").toBool()) return reject(s,403,"Use authenticated instance endpoint");
    input["model"] = selected["model"].toString();
    const auto url = "http://127.0.0.1:"+selected["port"].toString()+"/v1/chat/completions";
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::ContentTypeHeader,"application/json");
    request.setTransferTimeout(120000);
    request.setAttribute(QNetworkRequest::HttpPipeliningAllowedAttribute,false);
    request.setRawHeader("Connection","close");
    auto *reply = upstream.post(request,QJsonDocument(input).toJson(QJsonDocument::Compact));
    reply->setReadBufferSize(128*1024);
    auto *timer = new QTimer(reply);
    connect(timer,&QTimer::timeout,this,touch);
    timer->start(15000);
    connect(s,&QTcpSocket::disconnected,reply,[reply]{ if (!reply->isFinished()) reply->abort(); });
    auto send = [s,reply] {
        if (s->state()!=QTcpSocket::ConnectedState) return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (!s->property("headers").toBool()) {
            if (status<200 || status>=300) {
                reply->readAll();
                if (reply->isFinished()) reject(s,status>=400 && status<500 ? status : 503,"Engine rejected request");
                return;
            }
            s->setProperty("headers",true);
            const auto stream = reply->rawHeader("Content-Type").startsWith("text/event-stream");
            s->write("HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Type: ");
            s->write(stream ? "text/event-stream\r\n\r\n" : "application/json\r\n\r\n");
        }
        if (s->bytesToWrite()>bodyLimit) { s->abort(); return; }
        s->write(reply->readAll());
        if (reply->isFinished()) s->disconnectFromHost();
    };
    connect(reply,&QNetworkReply::readyRead,s,send);
    connect(reply,&QNetworkReply::finished,s,send);
    connect(reply,&QNetworkReply::finished,reply,&QObject::deleteLater);
}

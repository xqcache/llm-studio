#pragma once
#include "Protocol.h"
#include <QNetworkReply>

class Instances;
namespace Ocr {
inline constexpr int maxImage=16*1024*1024;
inline constexpr int maxResult=4*1024*1024;
void receive(QLocalSocket *socket,Instances &instances,const Data::Map &request);

inline QByteArray payload(const QString &model,int limit,const QString &prompt,const QByteArray &bytes) {
    const auto mime=bytes.startsWith("\x89PNG") ? "image/png" : "image/jpeg";
    const auto url=QString("data:%1;base64,").arg(mime)+QString::fromLatin1(bytes.toBase64());
    QJsonArray content{QJsonObject{{"type","text"},{"text",prompt}},
                       QJsonObject{{"type","image_url"},{"image_url",QJsonObject{{"url",url}}}}};
    QJsonObject body{{"model",model},{"stream",false},{"temperature",0},{"max_tokens",limit},
                     {"messages",QJsonArray{QJsonObject{{"role","user"},{"content",content}}}},
                     {"chat_template_kwargs",QJsonObject{{"enable_thinking",false}}}};
    return QJsonDocument(body).toJson(QJsonDocument::Compact);
}

inline QString content(const QJsonObject &choice) {
    const auto text=choice["message"].toObject()["content"].toString().trimmed();
    static const QRegularExpression fence(R"(^\x60{3}(?:md|markdown)\s*\n([\s\S]*)\n\x60{3}$)",QRegularExpression::CaseInsensitiveOption);
    const auto match=fence.match(text);
    return match.hasMatch()?match.captured(1).trimmed():text;
}

// One page per local connection. The peer can cancel by closing the socket.
// Binary content follows a bounded metadata line, outside the control protocol.
class Reply final : public QNetworkReply {
    QLocalSocket socket;
    QByteArray data;
    qint64 cursor=0;
    void finish(QString message={}) {
        if (isFinished()) return;
        setFinished(true);
        if (message.isEmpty()) {
            const auto obj=QJsonDocument::fromJson(data).object();
            if (obj.contains("error")) message=obj.value("error").toString("Recognition failed");
            else if (!obj.contains("choices")) message="Invalid OCR response";
        }
        if (!message.isEmpty()) setError(ProtocolFailure,message);
        socket.abort();
        emit finished();
    }
    qint64 readData(char *target,qint64 available) override {
        if (cursor>=data.size()) return -1;
        auto count=qMin<qint64>(available,data.size()-cursor);
        memcpy(target,data.constData()+cursor,size_t(count));
        cursor+=count;
        return count;
    }
  public:
    Reply(const Data::Map &instance,QString prompt,QByteArray image,QObject *parent=nullptr)
        : QNetworkReply(parent) {
        open(QIODevice::ReadOnly|QIODevice::Unbuffered);
        const auto header=Ipc::frame({{"op","ocr"},{"id",Data::idOf(instance)},{"generation",instance.value("generation")},
                                      {"prompt",prompt},{"bytes",image.size()}});
        connect(&socket,&QLocalSocket::connected,this,[this,header,image] {
            if (header.size()>Ipc::maxFrame || image.isEmpty() || image.size()>maxImage)
                return finish("Invalid prompt or image size");
            socket.write(header);
            socket.write(image);
        });
        connect(&socket,&QLocalSocket::readyRead,this,[this] {
            data+=socket.readAll();
            if (data.size()>maxResult) finish("OCR response too large");
        });
        connect(&socket,&QLocalSocket::disconnected,this,[this]{ finish(); });
        connect(&socket,&QLocalSocket::errorOccurred,this,[this](auto code){
            if (code!=QLocalSocket::PeerClosedError) finish(socket.errorString());
        });
        QTimer::singleShot(315000,this,[this]{ finish("Recognition timed out"); });
        QTimer::singleShot(0,this,[this]{ if (!isFinished()) socket.connectToServer(Ipc::endpoint()); });
    }
    qint64 bytesAvailable() const override { return data.size()-cursor+QNetworkReply::bytesAvailable(); }
    void abort() override { finish("Cancelled"); }
};
}

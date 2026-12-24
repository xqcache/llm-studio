#include "Ocr.h"
#include "Instances.h"
#include "engine/LaunchProfile.h"

using namespace Data;
namespace {
void reject(QLocalSocket *s,const QString &why) {
    s->write(Ipc::frame(Ipc::error(1,why)));
    s->disconnectFromServer();
}
}

void Ocr::receive(QLocalSocket *s,Instances &instances,const Map &req) {
    const int size=req.value("bytes").toInt();
    const auto prompt=req.value("prompt").toString();
    if (req.value("protocol").toInt()!=Ipc::version || size<1 || size>maxImage || prompt.isEmpty() || prompt.size()>8000)
        return reject(s,"Invalid OCR page or instruction");
    s->setReadBufferSize(size+1);
    auto send=[s,&instances,req,size,prompt] {
        if (s->property("submitted").toBool() || s->bytesAvailable()<size) return;
        s->setProperty("submitted",true);
        const auto image=s->read(size);
        if (!image.startsWith("\x89PNG\r\n\x1a\n") && !image.startsWith("\xff\xd8\xff"))
            return reject(s,"Expected a PNG or JPEG image");
        const auto key=idOf(req), generation=req.value("generation").toString();
        Map instance;
        for (const auto &v : instances.list()) {
            const auto row=v.toMap();
            if (idOf(row)==key && row.value("generation")==generation) instance=row;
        }
        if (instance.value("state")!="ready" || !instance.value("vision").toBool())
            return reject(s,"Vision instance changed or unavailable");
        const Map touch{{"op","touch"},{"id",key},{"generation",generation}};
        if (instances.command(touch).contains("error")) return reject(s,"Instance disconnected");
        auto *net=new QNetworkAccessManager(s);
        net->setProxy(QNetworkProxy::NoProxy);
        QNetworkRequest request(QUrl("http://127.0.0.1:"+instance.value("port").toString()+"/v1/chat/completions"));
        request.setHeader(QNetworkRequest::ContentTypeHeader,"application/json");
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        request.setTransferTimeout(300000);
        LaunchProfile::authorize(request,instance);
        const int limit=qMin(instance.value("replyLimit",4096).toInt(),instance.value("context").toInt());
        auto *reply=net->post(request,payload(instance.value("model").toString(),limit,prompt,image));
        auto *heartbeat=new QTimer(s);
        QObject::connect(heartbeat,&QTimer::timeout,reply,[&instances,touch,reply]{
            if (instances.command(touch).contains("error")) reply->abort();
        });
        heartbeat->start(5000);
        QObject::connect(s,&QLocalSocket::disconnected,reply,[reply]{ if (!reply->isFinished()) reply->abort(); });
        QObject::connect(reply,&QNetworkReply::readyRead,s,[reply]{
            if (reply->bytesAvailable()>maxResult) reply->abort();
        });
        QObject::connect(reply,&QNetworkReply::finished,s,[s,reply,heartbeat]{
            heartbeat->stop();
            if (s->state()!=QLocalSocket::ConnectedState) return;
            if (reply->error() || reply->bytesAvailable()>maxResult)
                return reject(s,"Vision request failed: "+reply->errorString());
            s->write(reply->readAll());
            s->disconnectFromServer();
        });
    };
    QObject::connect(s,&QLocalSocket::readyRead,s,send);
    send();
}

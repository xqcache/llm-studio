#pragma once
#include "Energy.h"
#include "Power.h"
#include "engine/LocalBackend.h"
#include "monitor/Counters.h"
#include <QtNetwork>

namespace Energy {
// Runs in the supervisor, so closing the window never stops accounting.
class WindowsMeter {
    WindowsSensors sensors;
    QNetworkAccessManager network;
    QTimer tick;
    QElapsedTimer elapsed;
    QPointer<QNetworkReply> pending;
    LocalBackend backend;
    Meter meter;
    QString id, file, marker;
    void sample() {
        if (pending) return;
        auto url = backend.health;
        url.setPath("/metrics");
        auto *reply = network.get(backend.request(url,1700));
        pending = reply;
        QObject::connect(reply,&QNetworkReply::finished,&tick,[this,reply] {
            reply->deleteLater();
            pending.clear();
            const auto body = reply->error()==QNetworkReply::NoError ? reply->readAll() : QByteArray{};
            const auto c = backend.tool=="llama" ? Counters::llama(body) : Counters::control(body);
            Counters::record(backend.tool,id,c,true);
            std::optional<Load> load;
            if (!c.isEmpty()) load = Load{c.value("prefill_input_tokens").toLongLong(),
                c.value("decode_output_tokens").toLongLong(),0,c.value("decode_wall_ms").toDouble(),
                c.value("busy").toBool()};
            double dt = elapsed.restart()/1000.;
            auto gpu = sensors.gpuWatts();
            if (gpu) *gpu *= dt;
            meter.add({QDateTime::currentDateTime(),dt,sensors.jobCpuJoules(),gpu,load,machineWatts()});
            write(file,meter.snapshot);
        });
    }
  public:
    explicit WindowsMeter(const LocalBackend &b, HANDLE job)
        : sensors(job), backend(b), meter({},{}){
        const auto pid = QCoreApplication::applicationPid();
        const auto now = QDateTime::currentMSecsSinceEpoch();
        auto model = idOf(b.entry);
        Map record{{"pid",pid},{"identity",List{0,now/1000,now%1000}},{"key",model}};
        id = sessionId(b.tool,record);
        marker = "run/studio-windows/" + b.tool + ".json";
        file = "run/energy/" + id + ".json";
        QDir().mkpath(path("run/energy"));
        write(marker,record);
        meter.snapshot = {{"id",id},{"engine",b.tool},{"model",model},{"version",1},{"label",b.model}};
        network.setProxy(QNetworkProxy::NoProxy);
        elapsed.start();
        QObject::connect(&tick,&QTimer::timeout,&tick,[this]{ sample(); });
        tick.start(2000);
    }
    ~WindowsMeter() {
        tick.stop();
        if (pending) pending->disconnect(&tick);
        meter.snapshot.remove("live");
        meter.snapshot["finished"] = true;
        write(file,meter.snapshot);
        QFile::remove(path(marker));
    }
};
}

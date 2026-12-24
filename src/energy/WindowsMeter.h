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
    QDateTime previousMachine;
    QPointer<QNetworkReply> pending;
    LocalBackend backend;
    Meter meter;
    QString id, marker;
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
            const auto at = QDateTime::currentDateTime();
            const bool gui = QFileInfo::exists(path("run/desktop.lock"));
            const auto system = machineWatts();
            History::machine(at,gui ? std::nullopt : system,previousMachine);
            meter.add({at,dt,sensors.jobCpuJoules(),gpu,load,{},system});
            History::save(meter.snapshot);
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
        write(marker,record);
        meter.snapshot = {{"id",id},{"engine",b.tool},{"model",model},{"version",1},{"label",b.model}};
        History::lockBaseline(meter.snapshot,now);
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
        History::save(meter.snapshot);
        QFile::remove(path(marker));
    }
};
}

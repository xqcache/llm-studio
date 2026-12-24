#include "Energy.h"
#include "Power.h"
#include "monitor/Counters.h"
#include "MacSensors.h"
#include "engine/Registry.h"
#include <QNetworkReply>
#include <sys/file.h>
#include <sys/stat.h>
using namespace Data;
using namespace Energy;

static std::optional<Load> readLoad(QNetworkAccessManager &net, int port, int pid, bool llama, const QString &id) {
    QNetworkRequest req(QUrl(QString("http://127.0.0.1:%1/status").arg(port)));
    if (llama) req.setUrl(QUrl(QString("http://127.0.0.1:%1/metrics").arg(port)));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    if (!llama && qEnvironmentVariableIsSet("SPLASH_API_KEY"))
        req.setRawHeader("Authorization", "Bearer " + qgetenv("SPLASH_API_KEY"));
    QEventLoop loop;
    QNetworkReply *reply = net.get(req);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(1700, reply, &QNetworkReply::abort);
    if (!reply->isFinished())
        loop.exec();
    std::optional<Load> result;
    if (reply->error() == QNetworkReply::NoError &&
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) {
        const auto body = reply->readAll();
        if (llama) {
            const auto c = Counters::llama(body);
            Counters::record("llama",id,c,true);
            if (!c.isEmpty()) result = Load{c.value("prefill_input_tokens").toLongLong(),
                c.value("decode_output_tokens").toLongLong(),0,0,c.value("busy").toBool()};
        } else result = Load::fromStatus(QJsonDocument::fromJson(body).object().toVariantMap(),pid);
    }
    delete reply;
    return result;
}

int main(int argc, char **argv) {
    umask(0077);
    QCoreApplication app(argc, argv);
    auto args = app.arguments();
    if (args.size() != 3)
        return 2;
    const auto *tool = Registry::find(args[1]);
    if (!tool)
        return 2;
    const auto record = read(tool->record());
    const auto id = sessionId(tool->id, record);
    const bool probe = args[2] == "--probe";
    if (id.isEmpty() || (!probe && args[2] != id))
        return 2;
    const auto root = QFileInfo(path(tool->directory())).canonicalFilePath();
    const auto model = record.value("key").toString();
    const int pid = record.value("pid").toInt(), port = record.value("port").toInt();
    auto running = [&] { return verify(record, root) && read(tool->record()) == record; };
    if (!running() || !safe(model) || model.contains('/') || port < 1024 || port > 65535)
        return 2;

    QFile lock(path("run/energy/" + id + ".lock"));
    if (!probe) {
        if (!QDir().mkpath(path("run/energy")) || !lock.open(QIODevice::ReadWrite))
            return 3;
        if (flock(lock.handle(), LOCK_EX | LOCK_NB) != 0)
            return 0;
    }
    Map state;
    if (!probe && (!History::restore(id,state) || (!state.isEmpty() &&
        (state.value("id") != id || state.value("model") != model))))
        return 4;
    state.remove("finished");
    state["id"] = id;
    state["model"] = model;
    state["version"] = 1;
    state["engine"] = tool->id;
    for (auto v : read("config/models.json").value("models").toList()) {
        auto m = v.toMap();
        if (m.value("id") == model)
            state["label"] = m["family"].toString() + " · " + m["quant"].toString() + " · " +
                             m["repo"].toString().section('/', 0, 0);
    }
    auto calibration = read("run/energy/idle.json");
    List idle;
    const auto age = QDateTime::currentSecsSinceEpoch() - calibration.value("time").toLongLong();
    if (age >= 0 && age < 86400)
        idle = calibration.value("watts").toList();
    const auto identity = record.value("identity").toList();
    if (!probe) History::lockBaseline(state,identity[1].toLongLong()*1000 + identity[2].toLongLong()/1000);
    Meter meter(state, idle);
    Sensors sensors;
    QNetworkAccessManager net;
    net.setProxy(QNetworkProxy::NoProxy);
    QTimer timer;
    QDateTime previousMachine;
    QElapsedTimer ticks, saved;
    ticks.start();
    int count = 0;
    auto sample = [&] {
        if (!running()) {
            app.quit();
            return;
        }
        auto load = readLoad(net, port, pid, tool->id == "llama", id);
        if (!running()) {
            app.quit();
            return;
        }
        auto cpu = sensors.cpuJoules(pid, root);
        auto gpu = sensors.gpuJoules();
        const double dt = ticks.restart() / 1000.;
        if (gpu && (*gpu > dt * 1000.))
            gpu.reset(); // invalid/reset energy counter
        const auto at = QDateTime::currentDateTime();
        const bool gui = QFileInfo::exists(path("run/desktop.lock"));
        const auto system = machineWatts();
        if (!probe) History::machine(at,gui ? std::nullopt : system,previousMachine);
        meter.add({at, dt, cpu, gpu, load, probe ? system : std::nullopt, system});
        const auto live = meter.snapshot.value("live").toMap();
        if (probe) {
            if (count > 0)
                qInfo().noquote() << QJsonDocument::fromVariant(live).toJson(QJsonDocument::Compact);
            if (++count >= 4)
                app.quit();
            return;
        }
        const int interval = !gui ? 30000
                             : 1900;
        if (!saved.isValid() || saved.elapsed() >= interval || count == 1) {
            if (History::save(meter.snapshot))
                saved.start();
            if (idle != meter.idleSamples() && meter.idleSamples().size() >= 5 &&
                (idle.size() < 5 || count % 30 == 0)) {
                idle = meter.idleSamples();
                write("run/energy/idle.json",
                      {{"time", QDateTime::currentSecsSinceEpoch()}, {"watts", idle}});
            }
        }
        ++count;
    };
    // The timer runs only for this verified service identity. No login items.
    timer.setTimerType(Qt::PreciseTimer);
    QObject::connect(&timer, &QTimer::timeout, &app, sample);
    timer.start(2000);
    QTimer::singleShot(0, &app, sample);
    const int rc = app.exec();
    if (!probe) {
        meter.snapshot.remove("live");
        meter.snapshot["finished"] = true;
        if (count > 0)
            History::save(meter.snapshot);
        if (idle != meter.idleSamples() && meter.idleSamples().size() >= 5)
            write("run/energy/idle.json",
                  {{"time", QDateTime::currentSecsSinceEpoch()}, {"watts", meter.idleSamples()}});
        lock.remove();
    }
    return rc;
}

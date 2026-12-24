#include "Telemetry.h"
#include "core/History.h"
#include "engine/Registry.h"
#include "energy/Power.h"
#include "monitor/Usage.h"
using namespace Data;

Telemetry::Telemetry(Map &info,qint64 child) : engine(info["engine"].toString()), pid(child) {
    session=engine+"-"+info["generation"].toString();
    info["sessionId"]=session;
    auto &state=meter.snapshot;
    state={{"id",session},{"model",info["modelId"]},{"engine",engine},{"version",1},{"label",info["model"]}};
    History::lockBaseline(state,QDateTime::currentMSecsSinceEpoch());
    elapsed.start();
}
Telemetry::~Telemetry() {
    if (!meter.snapshot.contains("timeMs")) return;
    meter.snapshot["finished"]=true;
    meter.snapshot.remove("live");
    History::save(meter.snapshot);
}
void Telemetry::sample(Map &info,const Map &c,bool exclusive,std::optional<double> machine) {
    const double dt=elapsed.restart()/1000.;
    std::optional<Energy::Load> load;
    if (!c.isEmpty()) {
        info["counters"]=c;
        info["inputTokens"]=c.value("prefill_input_tokens");
        info["outputTokens"]=c.value("decode_output_tokens");
        info["tokensPerSecond"]=Usage::realtime(c,previous,false);
        load=Energy::Load{info["inputTokens"].toLongLong(),info["outputTokens"].toLongLong(),
            c.value("prefill_wall_ms").toDouble(),c.value("decode_wall_ms").toDouble(),c.value("busy").toBool()};
        if (previous!=c && History::count(engine,session,c,true,&previous)) previous=c;
    } else {
        info.remove("counters");
        info.remove("tokensPerSecond");
    }
    std::optional<double> cpu,gpu;
#ifdef Q_OS_MACOS
    const auto root=QFileInfo(path(Registry::find(engine)->directory())).canonicalFilePath();
    if (!root.isEmpty()) cpu=sensors.cpuJoules(int(pid),root);
    gpu=sensors.gpuJoules();
    if (gpu && *gpu>dt*1000.) gpu.reset();
#elif defined(Q_OS_WIN)
    static Energy::WindowsSensors sensors;
    if (auto w=sensors.gpuWatts()) gpu=dt * *w;
#endif
    // Device-wide GPU and wall readings cannot be charged to every worker.
    if (!exclusive) { gpu.reset(); machine.reset(); }
    meter.add({QDateTime::currentDateTime(),dt,cpu,gpu,load,{},machine});
    const auto &s=meter.snapshot;
    const auto live=s.value("live").toMap();
    info.remove("watts");
    if (live.contains("watts")) info["watts"]=live["watts"];
    if (!exclusive) info["partialEnergy"]=true;
    bool measured=false;
    double wh=0;
    const auto days=s.value("days").toMap();
    for (const auto &entry : days) {
        const auto day=entry.toMap();
        if (day.contains("partialSec")) info["partialEnergy"]=true;
        for (auto key : {"incrementalWh","cpuWh","gpuWh","pendingWh"}) {
            measured |= day.contains(key);
            wh+=day.value(key).toDouble();
        }
    }
    if (measured) info["energyWh"]=wh;
    if ((!saved.isValid() || saved.elapsed()>=1900) && History::save(s)) saved.start();
}

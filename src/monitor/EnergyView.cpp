#include "core/History.h"
#include "engine/Studio.h"
#include "energy/Energy.h"
#include "energy/Power.h"
using namespace Data;

void Studio::refreshEnergy(const Map &record) {
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto today = QDate::currentDate();
    const auto shared = sharedInstance();
    const auto session = shared.isEmpty() ? Energy::sessionId(engine->id,record) : shared.value("sessionId").toString();
    const auto key = idOf(current);
    auto &index = energyIndex;
    bool changed = energyEngine != engine->id;
    if (changed) {
        index.clear();
        energyEngine=engine->id;
        energyRevision=0;
    }
    List updates;
    if (History::changes(engine->id,energyRevision,updates)) {
        for (const auto &v : updates) {
            auto item=v.toMap();
            index[item.value("id").toString()]=item;
            changed=true;
        }
    }
    const auto currentSession = index.value(session);
    const auto age = now - currentSession.value("timeMs").toLongLong();
    const bool fresh =
        !session.isEmpty() && age >= 0 && age <= 12000 && !currentSession.value("finished").toBool();
    auto live = fresh ? currentSession.value("live").toMap() : Map{};
    // Machine readings must not depend on model choice, readiness or helper health.
    const auto at = QDateTime::fromMSecsSinceEpoch(now);
    QString source;
    const auto watts = Energy::machineWatts(&source);
    if (!source.isEmpty()) live["systemSource"] = source;
    const double baseline = currentSession.value("systemBaselineW").toDouble();
    if (watts) {
        live["systemW"] = *watts;
        if (shared.isEmpty() && fresh && baseline > 0) {
            live["systemBaselineW"] = baseline;
            live["watts"] = qMax(0.,*watts-baseline);
        }
    } else {
        live.remove("systemW");
        live.remove("systemBaselineW");
    }
#ifdef Q_OS_WIN
    if (!watts && !live.contains("systemGpuW")) {
        static Energy::WindowsSensors sensors;
        if (auto w = sensors.gpuWatts()) live["systemGpuW"] = *w;
    }
#endif
    List machineUpdates;
    const bool stored = History::machine(at,watts,previousMachine,!images.generating() && background.instances().isEmpty() && session.isEmpty() && !changing && state=="off");
    const bool loaded = History::changes("machine",machineRevision,machineUpdates);
    for (const auto &v : std::as_const(machineUpdates)) {
        const auto item = v.toMap();
        machineIndex[item.value("id").toString()] = item;
        changed = true;
    }
    if (!legacyRead) {
        legacyDays = History::legacySystemDays();
        legacyRead = true;
    }
    QString notice = stored && loaded ? QString() : QStringLiteral("无法保存或读取整机电量，请检查数据目录");
#ifdef Q_OS_MACOS
    if (shared.isEmpty() && !session.isEmpty() && !fresh && (now - lastMeterStart > 30000 || lastMeterSession != session) &&
        !qEnvironmentVariableIsSet("LLM_STUDIO_SHOTS")) {
        lastMeterStart = now;
        lastMeterSession = session;
        auto binary = QCoreApplication::applicationDirPath() + "/llm-energy";
        if (QFileInfo(binary).isExecutable() && !QProcess::startDetached(binary, {engine->id, session}, home()))
            notice = QStringLiteral("推理能耗采集器启动失败，请检查应用权限");
    }
    if (shared.isEmpty() && !session.isEmpty() && !fresh &&
        !QFileInfo(QCoreApplication::applicationDirPath()+"/llm-energy").isExecutable()) {
        notice = QStringLiteral("应用缺少推理能耗采集器，请使用完整的 ModelIsle.app");
    }
#endif
    if (!changed && energy.value("notice")==notice && energy.value("sessionId") == session && energy.value("model") == key &&
        energy.value("date").toDate() == today && energy.value("live").toMap() == live)
        return;
    Map reports;
    List machineDays = legacyDays;
    for (const auto &item : std::as_const(machineIndex)) machineDays << item;
    for (auto &v : machineDays) {
        auto sample = v.toMap();
        auto days = sample.value("days").toMap();
        for (auto i=days.begin(); i!=days.end(); ++i) {
            const auto d = i.value().toMap();
            i.value() = Map{{"bands",d.value("systemBands")},{"seconds",d.value("systemSeconds")},
                            {"cpuWh",d.value("systemWh")},{"peakW",d.value("systemPeak")}};
        }
        sample["days"] = days;
        v = sample;
    }
    auto machine = Energy::report(machineDays,"machine","machine-"+today.toString(Qt::ISODate),today);
    auto series = energy["series"].toList();
    if (energy["sessionId"] != session) series.append(Map{});
    series.append(live);
    while (series.size()>90) series.removeFirst();
    QMap<QString, QString> names;
    QMap<QString, List> grouped;
    if (!key.isEmpty())
        names[key] = current.value("family").toString() + " · " + current.value("quant").toString();
    for (const auto &item : std::as_const(index)) {
        const auto &s = item;
        auto model = s.value("model").toString();
        grouped[model] << s;
        names[model] = s.value("label", model).toString();
    }
    if (names.isEmpty())
        names[QString()] = "未选择模型";
    QStringList ids = names.keys();
    if (ids.removeOne(key))
        ids.prepend(key);
    QStringList labels;
    for (const auto &id : ids) {
        QString latest;
        qint64 last = 0;
        for (auto &v : grouped[id]) {
            auto s = v.toMap();
            if (s["timeMs"].toLongLong() > last) {
                last = s["timeMs"].toLongLong();
                latest = s["id"].toString();
            }
        }
        if (id == record.value("key").toString() && !session.isEmpty())
            latest = session;
        reports[id] = Energy::report(grouped[id], id, latest, today);
        labels << names[id];
    }
    energy = {{"model", key},
              {"date", today},
              {"sessionId", session},
              {"running", record.value("key")},
              {"ids", ids},
              {"labels", labels},
              {"reports", reports},{"machine",machine},{"notice",notice},{"series",series},
              {"live", live},
              {"started", currentSession.contains("firstMs")
                              ? QDateTime::fromMSecsSinceEpoch(currentSession.value("firstMs").toLongLong())
                                    .toString("MM.dd HH:mm")
                              : QString()}};
    emit energyChanged();
}

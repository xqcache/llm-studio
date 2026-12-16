#include "engine/Studio.h"
#include "energy/Energy.h"
#include "energy/Power.h"
using namespace Data;

void Studio::refreshEnergy(const Map &record) {
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto today = QDate::currentDate();
    const auto session = Energy::sessionId(engine->id, record);
    const auto key = idOf(current);
    auto &index = energyIndex;
    // Read only records updated since the last scan. The collector replaces
    // each session atomically, including its live sample and its daily totals.
    QDir dir(path("run/energy"));
    bool changed = false;
    QSet<QString> present;
    for (const auto &entry : dir.entryInfoList({engine->id + "-*.json"}, QDir::Files | QDir::NoSymLinks)) {
        const auto id = entry.completeBaseName();
        present.insert(id);
        const auto stamp = entry.lastModified().toMSecsSinceEpoch();
        if (index.contains(id) && index.value(id).first == stamp)
            continue;
        auto sample = read("run/energy/" + entry.fileName());
        if (sample["version"].toInt() != 1 || sample["id"] != id || sample["engine"] != engine->id ||
            sample["model"].toString().isEmpty())
            continue;
        index[id] = {stamp, sample};
        changed = true;
    }
    for (const auto &id : index.keys()) {
        if (!present.contains(id)) {
            index.remove(id);
            changed = true;
        }
    }
    const auto currentSession = index.value(session).second;
    const auto age = now - currentSession.value("timeMs").toLongLong();
    const bool fresh =
        !session.isEmpty() && age >= 0 && age <= 12000 && !currentSession.value("finished").toBool();
    auto live = fresh ? currentSession.value("live").toMap() : Map{};
    if (session.isEmpty()) {
        if (auto w = Energy::machineWatts()) live["systemW"] = *w;
#ifdef Q_OS_WIN
        static Energy::WindowsSensors sensors;
        if (auto w = sensors.gpuWatts()) live["systemGpuW"] = *w;
#endif
    }
#ifdef Q_OS_MACOS
    if (!session.isEmpty() && !fresh && (now - lastMeterStart > 30000 || lastMeterSession != session) &&
        !qEnvironmentVariableIsSet("LLM_STUDIO_SHOTS")) {
        lastMeterStart = now;
        lastMeterSession = session;
        auto binary = QCoreApplication::applicationDirPath() + "/llm-energy";
        if (!QFileInfo::exists(binary))
            binary = path("bin/LLM Studio.app/Contents/MacOS/llm-energy");
        if (QFileInfo(binary).isExecutable())
            QProcess::startDetached(binary, {engine->id, session}, home());
    }
#endif
    if (!changed && energy.value("sessionId") == session && energy.value("model") == key &&
        energy.value("date").toDate() == today && energy.value("live").toMap() == live)
        return;
    Map reports, machines, devices;
    auto series = energy["series"].toList();
    if (energy["sessionId"] != session) series.clear();
    series.append(live);
    if (series.size()>90) series.removeFirst();
    QMap<QString, QString> names;
    QMap<QString, List> grouped;
    if (!key.isEmpty())
        names[key] = current.value("family").toString() + " · " + current.value("quant").toString();
    for (const auto &item : std::as_const(index)) {
        const auto &s = item.second;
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
        for (const QString prefix : {QString("system"),QString("device")}) {
            List projected;
            for (const auto &v : std::as_const(grouped[id])) {
                auto sample = v.toMap();
                auto days = sample.value("days").toMap();
                for (auto it=days.begin();it!=days.end();++it) {
                    auto d=it.value().toMap();
                    it.value()=Map{{"seconds",d.value(prefix+"Seconds")},{"cpuWh",d.value(prefix+"Wh")},
                                   {"peakW",d.value(prefix+"Peak")},{"input",d.value(prefix+"Tokens")}};
                }
                sample["days"]=days;
                projected << sample;
            }
            (prefix=="system" ? machines : devices)[id] = Energy::report(projected,id,latest,today);
        }
        labels << names[id];
    }
    energy = {{"model", key},
              {"date", today},
              {"sessionId", session},
              {"running", record.value("key")},
              {"ids", ids},
              {"labels", labels},
              {"reports", reports},{"systems",machines},{"devices",devices},{"series",series},
              {"live", live},
              {"started", currentSession.contains("firstMs")
                              ? QDateTime::fromMSecsSinceEpoch(currentSession.value("firstMs").toLongLong())
                                    .toString("MM.dd HH:mm")
                              : QString()}};
    emit energyChanged();
}

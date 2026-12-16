#include "Energy.h"
#include <algorithm>
using namespace Data;
namespace Energy {
QString sessionId(const QString &engine, const Map &record) {
    const auto identity = record.value("identity").toList();
    const int pid = record.value("pid").toInt();
    if (identity.size() != 3 || pid < 2 || identity[1].toLongLong() <= 0)
        return {};
    return QString("%1-%2-%3-%4")
        .arg(engine)
        .arg(pid)
        .arg(identity[1].toLongLong())
        .arg(identity[2].toLongLong());
}
std::optional<Load> Load::fromStatus(const Map &d, int pid) {
    if (!d.value("ready").toBool() || d.value("instance").toMap().value("pid").toInt() != pid)
        return {};
    const auto m = d.value("metrics").toMap(), scheduler = d.value("scheduler").toMap();
    for (const auto *key :
         {"prefill_input_tokens", "decode_output_tokens", "prefill_wall_ms", "decode_wall_ms"}) {
        bool ok = false;
        const double n = m.value(key).toDouble(&ok);
        if (!ok || !qIsFinite(n) || n < 0)
            return {};
    }
    return Load{m.value("prefill_input_tokens").toLongLong(), m.value("decode_output_tokens").toLongLong(),
                m.value("prefill_wall_ms").toDouble(), m.value("decode_wall_ms").toDouble(),
                scheduler.value("decoding").toInt() > 0 || scheduler.value("prefilling").toInt() > 0};
}
Meter::Meter(Map restored, List samples) : snapshot(std::move(restored)), idle(std::move(samples)) {
    snapshot.remove("live");
}
std::optional<double> Meter::baseline() const {
    if (idle.size() < 5)
        return {};
    auto sorted = idle;
    std::sort(sorted.begin(), sorted.end(),
              [](const auto &a, const auto &b) { return a.toDouble() < b.toDouble(); });
    return sorted.at(sorted.size() / 5).toDouble();
}
static void increment(Map &m, QString field, double delta) { m[field] = m.value(field).toDouble() + delta; }
// Local quarter-hour buckets let users change tariffs without rewriting history.
static void addBand(Map &day, const QString &channel, const QString &band, double wh) {
    auto values = day.value(channel).toMap();
    increment(values, band, wh);
    day[channel] = values;
}
void Meter::add(const Reading &s) {
    const auto before = previous;
    previous = s.load;
    const auto start = last;
    last = s.at;
    const auto dt = s.elapsed;
    const auto now = s.at.toMSecsSinceEpoch();
    snapshot["timeMs"] = now;
    snapshot.remove("live");
    // Never extrapolate across sleep, long stalls or a clock correction.
    if (!start.isValid() || dt <= 0 || dt > 10 || start >= s.at ||
        qAbs(start.msecsTo(s.at) - dt * 1000) > 2000)
        return;
    auto days = snapshot.value("days").toMap();
    const bool comparable = before && s.load && s.load->input >= before->input &&
                            s.load->output >= before->output && s.load->decodeMs >= before->decodeMs &&
                            s.load->prefillMs >= before->prefillMs;
    const bool active =
        comparable && (s.load->output != before->output || s.load->input != before->input ||
                       s.load->decodeMs > before->decodeMs || s.load->prefillMs > before->prefillMs ||
                       (before->busy && s.load->busy));
    const bool gpuOk = s.gpuJ && *s.gpuJ >= 0 && qIsFinite(*s.gpuJ);
    const bool cpuOk = s.cpuJ && *s.cpuJ >= 0 && qIsFinite(*s.cpuJ);
    const bool system = s.systemW && *s.systemW > 0 && qIsFinite(*s.systemW);
    const double base = snapshot.value("systemBaselineW").toDouble();
    const bool delta = base > 0 && s.serviceSystemW && *s.serviceSystemW > 0 && qIsFinite(*s.serviceSystemW);
    const bool inferred = delta || cpuOk || (gpuOk && comparable);
    if (!system && !gpuOk && !inferred)
        return;
    if (!snapshot.contains("firstMs"))
        snapshot["firstMs"] = start.toMSecsSinceEpoch();
    const double watts = gpuOk ? *s.gpuJ / dt : 0;
    if (comparable && !active && !before->busy && !s.load->busy && gpuOk) {
        idle.append(watts);
        while (idle.size() > 60)
            idle.removeFirst();
    }
    const auto floor = baseline();
    // Account for a session that started under load once idle samples arrive.
    if (floor && snapshot.value("pending").toBool()) {
        for (auto it = days.begin(); it != days.end(); ++it) {
            auto day = it.value().toMap();
            auto provisional = day.take("pendingWh").toDouble();
            auto seconds = day.take("pendingSec").toDouble();
            const auto corrected = qMax(0., provisional - seconds * (*floor) / 3600.);
            increment(day, "gpuWh", corrected);
            const auto bands = day.take("pendingBands").toMap();
            for (auto b = bands.begin(); b != bands.end() && provisional > 0; ++b)
                addBand(day, "bands", b.key(), b.value().toDouble() * corrected / provisional);
            it.value() = day;
        }
        snapshot.remove("pending");
    }
    const double gpuW = active && gpuOk ? qMax(0., watts - floor.value_or(0.)) : 0.;
    const double estimate = delta ? qMax(0.,*s.serviceSystemW-base) : gpuW + (cpuOk ? *s.cpuJ/dt : 0.);
    auto record = [&](const QDateTime &at, double share, bool final) {
        const auto date = at.date();
        const auto band = QString::number(at.time().msecsSinceStartOfDay() / 900000);
        const auto key = date.toString(Qt::ISODate);
        auto day = days.value(key).toMap();
        if (system || gpuOk) {
            const QString prefix = system ? "system" : "device";
            const double power = system ? *s.systemW : watts;
            increment(day,prefix+"Wh",power*dt*share/3600.);
            addBand(day, prefix+"Bands", band, power*dt*share/3600.);
            increment(day,prefix+"Seconds",dt*share);
            day[prefix+"Peak"] = qMax(day.value(prefix+"Peak").toDouble(),power);
            if (comparable && final)
                increment(day,prefix+"Tokens",s.load->input-before->input+s.load->output-before->output);
        }
        if (!inferred) {
            days[key] = day;
            return;
        }
        day["peakW"] = qMax(day["peakW"].toDouble(),estimate);
        increment(day, "seconds", dt * share);
        if (delta) {
            const double wh = estimate * dt * share / 3600.;
            increment(day, "incrementalWh", wh);
            addBand(day, "bands", band, wh);
        } else if (cpuOk) {
            increment(day, "cpuWh", *s.cpuJ * share / 3600.);
            addBand(day, "bands", band, *s.cpuJ * share / 3600.);
        }
        if (!delta && (!cpuOk || !gpuOk || !comparable))
            increment(day, "partialSec", dt * share);
        if (active) increment(day, "activeSec", dt * share);
        if (active && !delta) {
            if (gpuOk && !floor) {
                increment(day, "pendingWh", gpuW * dt * share / 3600.);
                increment(day, "pendingSec", dt * share);
                addBand(day, "pendingBands", band, gpuW * dt * share / 3600.);
                snapshot["pending"] = true;
            } else if (gpuOk) {
                increment(day, "gpuWh", gpuW * dt * share / 3600.);
                addBand(day, "bands", band, gpuW * dt * share / 3600.);
            }
        }
        if (comparable && final) {
            increment(day, "input", s.load->input - before->input);
            increment(day, "output", s.load->output - before->output);
        }
        days[key] = day;
    };
    // Valid readings span at most 12 seconds, so can cross just one boundary.
    const auto boundary = start.addMSecs(900000 - start.time().msecsSinceStartOfDay() % 900000);
    if (boundary < s.at) {
        const double share = double(start.msecsTo(boundary)) / start.msecsTo(s.at);
        record(start, share, false);
        record(boundary, 1. - share, true);
    } else {
        record(start, 1., true);
    }
    Map live{{"active", active}, {"valid", comparable}, {"watts", estimate}};
    if (delta) live["systemBaselineW"] = base;
    if (!inferred) live.remove("watts");
    if (system) live["systemW"] = *s.systemW;
    if (cpuOk)
        live["cpuW"] = *s.cpuJ / dt;
    if (gpuOk)
        live["systemGpuW"] = watts;
    if (gpuOk && comparable)
        live["gpuW"] = gpuW;
    if (floor)
        live["baselineW"] = *floor;
    snapshot["live"] = live;
    snapshot["days"] = days;
}
struct Total {
    double peakW = 0;
    double incremental = 0, cpu = 0, gpu = 0, pending = 0, seconds = 0, active = 0, partial = 0;
    qint64 input = 0, output = 0;
    Map bands;
    void add(const Map &day) {
        for (const auto *field : {"bands", "pendingBands"}) {
            const auto values = day.value(field).toMap();
            for (auto i = values.begin(); i != values.end(); ++i)
                increment(bands, i.key(), i.value().toDouble());
        }
        peakW = qMax(peakW,day.value("peakW").toDouble());
        incremental += day.value("incrementalWh").toDouble();
        cpu += day.value("cpuWh").toDouble();
        gpu += day.value("gpuWh").toDouble();
        pending += day.value("pendingWh").toDouble();
        seconds += day.value("seconds").toDouble();
        active += day.value("activeSec").toDouble();
        partial += day.value("partialSec").toDouble();
        input += day.value("input").toLongLong();
        output += day.value("output").toLongLong();
    }
    Map result() const {
        const double wh = incremental + cpu + gpu + pending;
        Map m{{"bands", bands}, {"wh", wh},         {"cpuWh", cpu},       {"gpuWh", gpu + pending}, {"seconds", seconds},
              {"active", active}, {"partial", partial}, {"pending", pending > 0}, {"input", input},
              {"output", output}};
        if (seconds > 0) m["averageW"] = wh * 3600 / seconds;
        if (peakW > 0) m["peakW"] = peakW;
        if (input + output > 0)
            m["perMillion"] = 1000000. * wh / (input + output);
        return m;
    }
};
Map report(const List &sessions, const QString &model, const QString &session, QDate today) {
    const auto monday = today.addDays(1 - today.dayOfWeek());
    Total latest, day, week, month, year, all;
    QMap<QDate, Total> daily;
    qint64 first = 0;
    for (const auto &v : sessions) {
        const auto sample = v.toMap();
        if (sample.value("model") != model)
            continue;
        const auto begin = sample.value("firstMs").toLongLong();
        if (begin > 0 && (!first || first > begin))
            first = begin;
        const auto days = sample.value("days").toMap();
        for (auto i = days.cbegin(); i != days.cend(); ++i) {
            const auto date = QDate::fromString(i.key(), Qt::ISODate);
            if (!date.isValid() || date > today)
                continue;
            const auto row = i.value().toMap();
            all.add(row);
            if (sample.value("id") == session)
                latest.add(row);
            if (date == today)
                day.add(row);
            if (date >= monday)
                week.add(row);
            if (date.year() == today.year() && date.month() == today.month()) month.add(row);
            if (date.year() == today.year())
                year.add(row);
            daily[date].add(row);
        }
    }
    List bars;
    double peak = 0;
    for (int i = 6; i >= 0; --i) {
        const auto d = today.addDays(-i);
        auto m = daily.value(d).result();
        m["date"] = i ? d.toString("M/d") : QString("今天");
        peak = qMax(peak, m.value("wh").toDouble());
        bars << m;
    }
    return {
        {"session", latest.result()},
        {"today", day.result()},
        {"week", week.result()},
        {"month", month.result()},
        {"year", year.result()},
        {"all", all.result()},
        {"bars", bars},
        {"peak", peak},
        {"since", first ? QDateTime::fromMSecsSinceEpoch(first).toString("yyyy.MM.dd HH:mm") : QString()}};
}
} // namespace Energy

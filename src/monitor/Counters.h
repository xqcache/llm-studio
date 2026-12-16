#pragma once
#include "core/Data.h"

namespace Counters {
using namespace Data;
// llama-server exposes cumulative seconds and tokens in Prometheus text format.
inline Map llama(const QByteArray &body) {
    Map raw;
    for (auto line : body.split('\n')) {
        if (!line.startsWith("llamacpp:")) continue;
        const auto pair = line.simplified().split(' ');
        if (pair.size() < 2) continue;
        bool ok = false;
        auto value = pair[1].toDouble(&ok);
        if (ok && qIsFinite(value) && value >= 0)
            raw[QString::fromLatin1(pair[0].split('{').first().mid(9))] = value;
    }
    if (!raw.contains("prompt_tokens_total") || !raw.contains("tokens_predicted_total")) return {};
    Map out{{"prefill_input_tokens", raw["prompt_tokens_total"]},
            {"decode_output_tokens", raw["tokens_predicted_total"]},
            {"busy",raw.value("requests_processing").toInt() > 0}};
    if (raw.contains("prompt_seconds_total")) out["prefill_wall_ms"] = raw["prompt_seconds_total"].toDouble()*1000.;
    if (raw.contains("tokens_predicted_seconds_total")) out["decode_wall_ms"] = raw["tokens_predicted_seconds_total"].toDouble()*1000.;
    if (raw.contains("requests_total")) out["requests"] = raw["requests_total"];
    return out;
}

inline Map control(const QByteArray &body) {
    const auto doc = QJsonDocument::fromJson(body).object();
    const auto totals = doc.value("totals").toObject();
    if (!totals["prompt_tokens"].isDouble() || !totals["output_tokens"].isDouble()) return {};
    auto phase = doc.value("live").toObject().value("state").toString();
    return {{"prefill_input_tokens",totals["prompt_tokens"].toVariant()},
            {"decode_output_tokens",totals["output_tokens"].toVariant()},
            {"decode_wall_ms",totals["decode_ms"].toVariant()},
            {"requests",totals["requests"].toVariant()},
            {"busy",phase == "reading" || phase == "generating"}};
}

// Keep the cursor and its hourly deltas in one atomic document.
inline void record(const QString &name, const QString &session, const Map &c, bool managed) {
    if (c.isEmpty() || session.isEmpty()) return;
    QDir().mkpath(path("run/usage"));
    const QString file = "run/usage/" + name + ".json";
    QLockFile lock(path(file + ".lock"));
    if (!lock.tryLock()) return;
    auto doc = read(file);
    auto hours = doc["hours"].toMap();
    auto prior = doc["cursor"].toMap();
    const bool first = doc["session"].toString() != session;
    if (!first && prior == c) return;
    if (first) prior = managed ? Map{} : c;
    auto key = QDateTime::currentDateTime().toString("yyyy-MM-dd-HH");
    auto row = hours.value(key,List{0,0,0,0}).toList();
    if (row.size() != 4) return;
    const QStringList keys{"prefill_input_tokens","decode_output_tokens","cached","requests"};
    for (int i = 0; i < 4; ++i) {
        auto n = c.value(keys[i]).toLongLong(), old = prior.value(keys[i]).toLongLong();
        if (n >= 0) row[i] = row[i].toLongLong() + (n < old ? n : n-old);
    }
    hours[key] = row;
    write(file, {{"hours",hours},{"cursor",c},{"session",session}});
}
}

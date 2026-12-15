#include "Usage.h"
using namespace Data;

QVariant Usage::realtime(const Map &metrics, const Map &previous, bool prefill) {
    const QString count = prefill ? "prefill_input_tokens" : "decode_output_tokens";
    const QString clock = prefill ? "prefill_wall_ms" : "decode_wall_ms";
    if (!metrics.contains(count) || !metrics.contains(clock) || !previous.contains(count) ||
        !previous.contains(clock))
        return {};
    const auto tokens = metrics.value(count).toLongLong() - previous.value(count).toLongLong();
    const auto elapsed = metrics.value(clock).toDouble() - previous.value(clock).toDouble();
    if (tokens < 0 || elapsed < 0 || (elapsed == 0 && tokens > 0))
        return {};
    return tokens == 0 ? 0.0 : tokens * 1000.0 / elapsed;
}

QVariant Usage::average(const Map &metrics, bool prefill) {
    const double tokens = metrics.value(prefill ? "prefill_input_tokens" : "decode_output_tokens").toDouble();
    const double elapsed = metrics.value(prefill ? "prefill_wall_ms" : "decode_wall_ms").toDouble();
    // Use elapsed active time, not the mean of samples, which would include idle zeros.
    if (tokens <= 0 || elapsed <= 0 || !qIsFinite(tokens) || !qIsFinite(elapsed))
        return {};
    return tokens * 1000.0 / elapsed;
}

Map Usage::report(const Map &hours, QDate today, int period, int offset) {
    if (period < 0 || period > 2 || offset > 0)
        return {};
    QDate start, end;
    int binCount;
    QString caption;
    if (period == 0) {
        start = today.addDays(offset);
        end = start.addDays(1);
        binCount = 24;
        caption = start.toString("yyyy 年 M 月 d 日");
    } else if (period == 1) {
        start = today.addDays(1 - today.dayOfWeek() + 7LL * offset);
        end = start.addDays(7);
        binCount = 7;
        caption = start.toString("yyyy.MM.dd") + " – " + end.addDays(-1).toString("yyyy.MM.dd");
    } else {
        start = QDate(today.year(), 1, 1).addYears(offset);
        end = start.addYears(1);
        binCount = 12;
        caption = start.toString("yyyy 年");
    }
    if (!start.isValid() || !end.isValid())
        return {};
    struct Count {
        qint64 input = 0, output = 0, cached = 0, requests = 0;
        void add(const List &v) {
            input += v[0].toLongLong();
            output += v[1].toLongLong();
            cached += v[2].toLongLong();
            requests += v[3].toLongLong();
        }
        Map map() const {
            return {{"input", input},
                    {"output", output},
                    {"cached", cached},
                    {"requests", requests},
                    {"total", input + output}};
        }
    };
    Count total;
    QVector<Count> bars(binCount);
    const auto first = start.toString(Qt::ISODate), last = end.toString(Qt::ISODate);
    for (auto i = hours.lowerBound(first); i != hours.cend() && i.key() < last; ++i) {
        auto date = QDate::fromString(i.key().left(10), Qt::ISODate);
        auto row = i.value().toList();
        if (!date.isValid() || row.size() != 4)
            continue;
        const int bucket = period == 0   ? i.key().right(2).toInt()
                           : period == 1 ? date.dayOfWeek() - 1
                                         : date.month() - 1;
        if (bucket < 0 || bucket >= binCount)
            continue;
        bars[bucket].add(row);
        total.add(row);
    }
    Map result = total.map();
    List series;
    qint64 peak = 1;
    for (int i = 0; i < binCount; i++) {
        Map row = bars[i].map();
        row["label"] = period == 0   ? QString("%1:00").arg(i, 2, 10, QChar('0'))
                       : period == 1 ? start.addDays(i).toString("M/d")
                                     : QString::number(i + 1) + " 月";
        peak = qMax(peak, bars[i].input + bars[i].output);
        series << row;
    }
    result["bars"] = series;
    result["peak"] = peak;
    result["caption"] = caption;
    result["older"] = !hours.isEmpty() && hours.firstKey() < first;
    return result;
}

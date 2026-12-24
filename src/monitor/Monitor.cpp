#include "engine/Studio.h"
#include "Usage.h"
#include "Counters.h"
#ifndef Q_OS_WIN
#ifdef Q_OS_MACOS
#include <libproc.h>
#include <sys/sysctl.h>
#endif
#include <unistd.h>
#include <signal.h>
#include <cerrno>
#endif
using namespace Data;
#ifndef Q_OS_WIN
namespace {
bool isManaged(const Map &record) {
    auto id = record.value("identity").toList();
    int p = record.value("pid").toInt();
    if (id.size() != 3 || p <= 1)
        return false;
#ifdef Q_OS_MACOS
    struct proc_bsdinfo b{};
    return proc_pidinfo(p, PROC_PIDTBSDINFO, 0, &b, sizeof b) == sizeof b && b.pbi_pid == unsigned(p) &&
           b.pbi_uid == getuid() && b.pbi_uid == id[0].toUInt() && b.pbi_status != 5 &&
           b.pbi_start_tvsec == id[1].toULongLong() && b.pbi_start_tvusec == id[2].toULongLong();
#else
    return false;
#endif
}
} // namespace
#ifdef Q_OS_MACOS
QString Studio::chip() const {
    char brand[128] = {};
    size_t length = sizeof(brand);
    if (sysctlbyname("machdep.cpu.brand_string", brand, &length, nullptr, 0) != 0)
        return QSysInfo::currentCpuArchitecture();
    return QString::fromUtf8(brand, qMin(length, sizeof(brand))).split(QChar::Null).first().trimmed();
}
QString Studio::memory() const {
    uint64_t bytes = 0;
    size_t length = sizeof(bytes);
    if (sysctlbyname("hw.memsize", &bytes, &length, nullptr, 0) != 0)
        return "—";
    return QString::number(bytes / (1024ULL * 1024 * 1024)) + " GiB";
}
#else
QString Studio::chip() const { return QSysInfo::currentCpuArchitecture(); }
QString Studio::memory() const { return "—"; }
#endif
#endif
void Studio::focusLog(QString generation) {
    logGeneration = generation;
    readLog();
}
void Studio::readLog() {
    auto row = sharedInstance();
    if (!logGeneration.isEmpty()) {
        for (const auto &v : background.instances())
            if (v.toMap().value("generation")==logGeneration) row=v.toMap();
    }
    QString file;
    if (QRegularExpression("^[a-f0-9]{16}$").match(idOf(row)).hasMatch())
        file = path("run/logs/"+idOf(row)+".log");
#ifdef Q_OS_WIN
    else if (engine) file = inference.backend().log();
#else
    else if (engine) file = path(engine->log());
#endif
    if (file!=lastLogPath) {
        lastLogPath=file;
        lastLogSize=-1;
        log.clear();
        emit logChanged();
    }
    if (file.isEmpty()) return;
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly) || f.size() == lastLogSize)
        return;
    lastLogSize = f.size();
    if (f.size() > 200000)
        f.seek(f.size() - 200000);
    log = QString::fromUtf8(f.readAll());
    emit logChanged();
}
QStringList Studio::lines(QString query, QString filter) const {
    QStringList result;
    for (auto &s : log.split('\n', Qt::SkipEmptyParts)) {
        if (!s.contains(query, Qt::CaseInsensitive))
            continue;
        if (filter == "警告与错误" &&
            !s.contains(QRegularExpression("error|failed|warn|waiting|denied|exception",
                                           QRegularExpression::CaseInsensitiveOption)))
            continue;
        result << s;
    }
    return result.mid(qMax<qsizetype>(0, result.size() - 1000));
}
Map Studio::sharedInstance() const {
    if (!engine || state!="off" || changing || current.isEmpty()) return {};
    for (const auto &entry : background.instances()) {
        const auto row = entry.toMap();
        if (row.value("modelId")==idOf(current) && row.value("engine")==engine->id && row.value("state")!="failed")
            return row;
    }
    return {};
}

void Studio::pollSharedMetrics() {
    const auto row = sharedInstance();
    const auto generation = row.value("generation").toString();
    if (metricGeneration!=generation) {
        metricGeneration = generation;
        points.clear();
        previous.clear();
        metrics.clear();
        emit sample();
    }
    if (generation.isEmpty() || row.value("state")!="ready") return;
    metrics["context"] = row.value("context");
#ifndef Q_OS_WIN
    if (row.value("metricsFormat")=="status") {
        auto status=row.value("resources").toMap();
        status["metrics"]=row.value("counters");
        updateMetrics(status);
        return;
    }
#endif
    applyCounters(row.value("counters").toMap());
}
void Studio::report(QString next, QString reason) {
    state = next;
    detail = reason;
    if (next == "off") uptime = "00:00:00";
    if ((next=="off" && sharedInstance().isEmpty()) || (next!="off" && !metricGeneration.isEmpty())) {
        metricGeneration.clear();
        points.clear();
        previous.clear();
        if (!metrics.isEmpty()) {
            metrics.clear();
            emit sample();
        }
    }
    emit stateChanged();
}
#ifndef Q_OS_WIN
void Studio::poll() {
    if (!engine) {
        report("off", "未找到推理工具");
        return;
    }
    if (engine->id == "splash" && sharedInstance().isEmpty()) refreshUsage();
    else readCounters();
    readLog();
    const auto record = read(engine->record());
    const bool managed = isManaged(record);
    refreshEnergy(managed ? record : Map{});
    if (changing) return;
    if (!managed) {
        // Prune only a dead process, under the controller's own lock.
        const int old = record.value("pid").toInt();
        if (old > 1 && ::kill(old, 0) == -1 && errno == ESRCH) {
            Guard g;
            if (g.locked && read(engine->record()) == record)
                QFile::remove(path(engine->record()));
        }
        if (pid > 0 && state != "stopping")
            emit message("服务已退出，请查看运行日志");
        pid = 0;
        report("off", record.isEmpty() ? "服务未启动" : "进程记录已失效");
        pollSharedMetrics();
        return;
    }
    const int target = record["pid"].toInt();
    if (pid != target) {
        pid = target;
        started = record["identity"].toList().at(1).toLongLong();
        points.clear();
        previous.clear();
        metrics.clear();
        emit sample();
        report("starting", "正在加载模型权重");
    }
    qint64 sec = qMax<qint64>(0, QDateTime::currentSecsSinceEpoch() - started);
    uptime = QStringLiteral("%1:%2:%3")
                 .arg(sec / 3600, 2, 10, QChar('0'))
                 .arg(sec / 60 % 60, 2, 10, QChar('0'))
                 .arg(sec % 60, 2, 10, QChar('0'));
    emit stateChanged();
    if (probe)
        return;
    auto port = record["port"].toInt();
    if (port < 1024 || port > 65535)
        return;
    QNetworkRequest request(QUrl(QString("http://127.0.0.1:%1/status").arg(port)));
    const bool llama = engine->id == "llama";
    if (llama) request.setUrl(QUrl(QString("http://127.0.0.1:%1/props").arg(port)));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(2500);
    if (!llama && qEnvironmentVariableIsSet("SPLASH_API_KEY"))
        request.setRawHeader("Authorization", "Bearer " + qgetenv("SPLASH_API_KEY"));
    auto *r = local.get(request);
    probe = r;
    connect(r, &QNetworkReply::finished, this, [this, r, target, record] {
        r->deleteLater();
        probe.clear();
        if (changing || pid != target || !isManaged(record))
            return;
        auto d = QJsonDocument::fromJson(r->readAll()).object().toVariantMap();
        if (r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 401) {
            report("error", "API 密钥不匹配");
            return;
        }
        if (engine->id == "llama") {
            const auto ctx = d.value("default_generation_settings").toMap().value("n_ctx").toInt();
            if (ctx <= 0) {
                report("starting","等待 llama-server 就绪");
                return;
            }
            if (config.value("vision").toBool() && !d.value("modalities").toMap().value("vision").toBool()) {
                report("error","服务未报告视觉能力");
                return;
            }
            report("running","llama.cpp 已就绪");
            auto req = r->request();
            auto url = req.url();
            url.setPath("/metrics");
            req.setUrl(url);
            auto *next = local.get(req);
            probe = next;
            connect(next, &QNetworkReply::finished, this, [this,next,target,ctx] {
                next->deleteLater();
                probe.clear();
                if (target != pid || changing) return;
                metrics["context"] = ctx;
                llamaMetrics(next->readAll());
            });
            return;
        }
        if (!d.isEmpty() && d["instance"].toMap()["pid"].toInt() != target) {
            report("error", "端口属于其他进程");
            return;
        }
        if (d.value("ready").toBool()) {
            report("running", d.value("weights").toMap().value("released").toBool()
                                  ? "权重已释放，等待下一次请求"
                                  : "服务已就绪");
            updateMetrics(d);
            return;
        }
        if (state == "running" || state == "unavailable") {
            report("unavailable", "暂时无法读取服务状态");
            return;
        }
        const QString tail = log.right(1400);
        if (tail.contains("Waiting for sufficient available memory"))
            report("waiting", "等待可用内存");
        else
            report("starting", tail.contains("Warming up") ? "正在预热推理引擎" : "正在加载模型权重");
    });
}
void Studio::updateMetrics(Map d) {
    auto m = d.value("metrics").toMap(), kv = d.value("kv").toMap(), disk = d.value("disk").toMap();
    const auto cache = d.value("cache").toMap();
    auto speed = Usage::realtime(m, previous, false), prefill = Usage::realtime(m, previous, true);
    auto scheduler = d.value("scheduler").toMap();
    previous = m;
    points.append({speed.toDouble(), prefill.toDouble()});
    if (points.size() > 2401)
        points.removeFirst();
    metrics = {{"speed", speed},
               {"context", metrics.value("context")},
               {"decoding", scheduler.value("decoding").toInt() > 0},
               {"prefilling", scheduler.value("prefilling").toInt() > 0},
               {"average", Usage::average(m, false)},
               {"averagePrefill", Usage::average(m, true)},
               {"prefill", prefill},
               {"ttft", m["ttft_ms"].toMap().value("p50")},
               {"memory", d.value("memory_actual").toMap().value("current_bytes")},
               {"kv", kv.value("active_bytes")},
               {"pages", kv.value("pages_active")},
               {"disk", disk.value("used_bytes")},
               {"limit", disk.value("limit_bytes")},
               {"writes", disk.value("written_last_day_bytes")},
               {"hourWrites", disk.value("written_last_hour_bytes")},
               {"writeBudget", disk.value("write_budget_bytes")},
               {"gated", disk.value("writes_gated")},
               {"available", disk.value("volume_available_bytes")},
               {"diskKv", disk.value("kv_bytes")},
               {"diskState", d.value("state").toMap().value("disk_bytes")},
               {"hitRate", cache.value("token_hit_rate")},
               {"promptTokens", cache.value("prompt_tokens")},
               {"reused", cache.value("reused_tokens")},
               {"diskReused", cache.value("reused_disk_tokens")},
               {"accepted", m.value("draft_acceptance_rate")},
               {"requests", d.value("requests").toMap().value("completed")},
               {"resident", d.value("memory_plan")
                                .toMap()
                                .value("budget")
                                .toMap()
                                .value("context_bounds")
                                .toMap()
                                .value("resident")}};
    History::sample(engine->id,idOf(current),metrics);
    emit sample();
}
#endif
List Studio::history(bool prefill, int minutes) const {
    List values;
    int step = qMax(1, minutes);
    for (int i = 40; i >= 0; i--) {
        int end = points.size() - i * step, begin = qMax(0, end - step);
        if (end <= begin) {
            values << 0.;
            continue;
        }
        double sum = 0;
        for (int j = begin; j < end; j++)
            sum += prefill ? points[j].second : points[j].first;
        values << sum / (end - begin);
    }
    return values;
}

List Studio::usage() const { return {usageReport(0, 0), usageReport(1, 0), usageReport(2, 0)}; }

Map Studio::usageReport(int period, int offset) const {
    return Usage::report(hours, usageDate.isValid() ? usageDate : QDate::currentDate(), period, offset);
}

#ifndef Q_OS_WIN
void Studio::refreshUsage() {
    const auto today = QDate::currentDate();
    if (usageDate != today || usageEngine!=engine->id) {
        if (!loadUsage()) return;
        usageDate = today;
        emit usageChanged();
    }
    if (collecting || changing || QDateTime::currentSecsSinceEpoch() < retryAt)
        return;
    const QFileInfo live(path(engine->log())), prior(path("run/logs/" + engine->id + ".previous.log"));
    if (!live.exists() && !prior.exists())
        return;
    // A rotated file can be exactly as long as its predecessor.
    auto signature = [](QFileInfo file) {
        return QString(":%1:%2:%3")
            .arg(file.birthTime().toMSecsSinceEpoch())
            .arg(file.size())
            .arg(file.lastModified().toMSecsSinceEpoch());
    };
    const auto stamp = engine->id + signature(live) + signature(prior);
    if (usageSignature == stamp)
        return;
    collecting = true;
    auto *job = new QProcess(this);
    auto finish = [this, job, stamp](bool success) {
        job->deleteLater();
        collecting = false;
        if (!engine || engine->id != "splash") return;
        if (!success) {
            retryAt = QDateTime::currentSecsSinceEpoch() + 30;
            usageError = "用量同步失败，暂时显示上次记录";
            emit usageChanged();
            return;
        }
        if (!loadUsage()) return;
        usageSignature = stamp;
        usageError.clear();
        emit usageChanged();
    };
    connect(job, &QProcess::errorOccurred, this, [finish](auto code) {
        if (code == QProcess::FailedToStart)
            finish(false);
    });
    connect(job, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
        finish(!code && status == QProcess::NormalExit);
    });
    splashControl(job,"usage");
}
#endif

bool Studio::loadUsage() {
    if (usageEngine!=engine->id) {
        usageEngine=engine->id;
        usageRevision=-1;
        hours.clear();
    }
    if (History::usage(engine->id,hours,usageRevision)) return true;
    usageError="无法读取本机历史数据库";
    emit usageChanged();
    return false;
}
void Studio::readCounters() {
    const auto before=usageRevision;
    const auto name=usageEngine;
    if (!loadUsage()) return;
    const auto today = QDate::currentDate();
    if (name!=usageEngine || before!=usageRevision || today!=usageDate || usageError.isEmpty()) {
        usageDate = today;
        usageError = "按服务累计指标增量统计，未提供的请求数和缓存量不计入";
        emit usageChanged();
    }
}

void Studio::llamaMetrics(const QByteArray &body) {
    applyCounters(Counters::llama(body));
}
void Studio::applyCounters(Map c) {
    if (c.isEmpty()) {
        metrics.clear();
        emit sample();
        return;
    }
    auto speed = Usage::realtime(c,previous,false), prefill = Usage::realtime(c,previous,true);
    points.append({speed.toDouble(),prefill.toDouble()});
    if (points.size() > 2401) points.removeFirst();
    previous = c;
    metrics = {{"speed",speed},{"prefill",prefill},{"decoding",speed.toDouble()>0},
               {"prefilling",prefill.toDouble()>0},{"average",Usage::average(c,false)},
               {"averagePrefill",Usage::average(c,true)},{"context",metrics.value("context")},
               {"promptTokens",c["prefill_input_tokens"]},{"outputTokens",c["decode_output_tokens"]},
               {"requests",c.value("requests")}};
#ifdef Q_OS_WIN
    History::sample(engine->id,idOf(inference.backend().entry),metrics);
#else
    History::sample(engine->id,idOf(current),metrics);
#endif
    emit sample();
}

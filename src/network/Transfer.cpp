#include "Transfer.h"
#include "DownloadRoute.h"
#include <QtConcurrent>
using namespace Data;
Transfer::Transfer(QObject *p) : QObject(p) {
    connect(&rate.timer, &QTimer::timeout, this, [this] {
        rate.sample(out.size());
        emit changed();
    });
}
void Transfer::synchronize(const List &rows, std::function<void(QString, QString)> control) {
    QList<Transfer *> next;
    for (const auto &entry : rows) {
        const auto state = entry.toMap();
        const auto id = idOf(state);
        if (id.isEmpty()) continue;
        Transfer *task = nullptr;
        for (auto *t : others)
            if (t->modelId() == id) { task = t; break; }
        if (!task) {
            task = new Transfer(this);
            task->remote = control;
        }
        if (task->job != state) {
            task->job = state;
            emit task->changed();
        }
        next << task;
    }
    if (next == others) return;
    for (auto *t : others)
        if (!next.contains(t)) t->deleteLater();
    others = next;
    emit tasksChanged();
}
List Transfer::tasks() const {
    List result;
    if (!job.isEmpty()) result << QVariant::fromValue(const_cast<Transfer *>(this));
    for (auto *t : others) result << QVariant::fromValue(t);
    return result;
}
bool Transfer::contains(const QString &id) const {
    if (!job.isEmpty() && modelId() == id) return true;
    for (auto *t : others)
        if (t->modelId() == id) return true;
    return false;
}
void Transfer::interruptAll() {
    interruptForExit();
    for (auto *t : others) t->interruptForExit();
}
Map Transfer::status() const {
    if (remote) return job;
    auto size = done;
    for (int i = index; i < parts.size(); ++i) {
        const auto part = parts[i].toMap();
        size += qMin(QFileInfo(part["tmp"].toString()).size(), part["size"].toLongLong());
    }
    Map result{{"name", job.value("repo")},
            {"quant", job.value("quant")},
            {"phase", phase},
            {"error", problem},
            {"done", size},
            {"total", total},
            {"speed", rate.value},
            {"index", index + 1},
            {"count", parts.size()},
            {"id", modelId()}};
    const auto route=DownloadRoute::resolve(job.value("downloadProxyOverride"),property("tool").toBool());
    result["route"]=route=="system" || route=="direct" ? route : QString("custom");
    if (job.contains("draftBase")) {
        result["kind"] = "draft";
        result["engine"] = job.value("draftChoice").toMap().value("engine","splash");
        result["revision"] = job.value("draftPackage").toMap().value("revision");
    }
    return result;
}
void Transfer::detach() {
    if (reply) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
        reply.clear();
    }
    out.close();
    rate.stop();
}
void Transfer::fail(QString msg) {
    detach();
    phase = "失败";
    problem = msg;
    emit changed();
    emit message(msg);
}
void Transfer::complete(bool ok, const QString &why) {
    if (!ok) {
        fail(why);
        return;
    }
    const bool picture = job.value("picture").toBool();
    const bool draft = job.value("componentOnly").toBool();
    const bool linked = !job.value("bindTarget").toMap().isEmpty();
    detach();
    job.clear();
    phase.clear();
    parts.clear();
    emit tasksChanged();
    emit changed();
    emit message(picture ? "图片生成文件校验完成" : linked ? "DFlash2 已校验并关联到所选模型" : draft ? "DFlash2 已校验并加入模型组件" : "模型文件校验完成，已加入本地模型");
}
void Transfer::reconnectModel() {
    // Image tool installers share this class, but always use the system route.
    if (job.contains("downloadProxyOverride") || property("tool").toBool() || phase != "下载中" || !reply) return;
    detach();
    next();
}
void Transfer::pause() {
    if (remote) return remote("pause", modelId());
    if (phase != "下载中")
        return;
    detach();
    phase = "已暂停";
    emit changed();
}
void Transfer::resume() {
    if (remote) return remote("resume", modelId());
    if (phase != "失败" && phase != "已暂停")
        return;
    problem.clear();
    next();
}
void Transfer::interruptForExit() {
    interrupted->store(true);
    detach(); // Retain .part files for a subsequent resume.
}

void Transfer::cancel() {
    if (remote) return remote("cancel", modelId());
    if (phase == "校验中" || phase == "安装中" || job.isEmpty())
        return;
    detach();
    for (auto v : parts)
        QFile::remove(v.toMap().value("tmp").toString());
    job.clear();
    phase.clear();
    parts.clear();
    emit tasksChanged();
    emit changed();
    emit message("已取消下载");
}
void Transfer::begin(Map model, List files, bool paused) {
    if (busy()) {
        emit message("请先完成当前任务");
        return;
    }
    job = model;
    index = 0;
    total = done = 0;
    parts.clear();
    problem.clear();

    for (auto v : files) {
        auto f = v.toMap();
        const auto tmp = path("cache/downloads/" + digest((model.value("picture").toBool()?QString("image:"):QString())+f.value("url").toString()) + ".part");
        f["tmp"] = tmp;
        parts << f;
        total += f.value("size").toLongLong();
    }
    phase = paused ? "已暂停" : "准备中";
    emit tasksChanged();
    if (!paused) next();
    else emit changed();
}
void Transfer::next() {
    if (index >= parts.size()) {
        phase = "安装中";
        emit changed();
        emit validated(job, parts);
        return;
    }
    const auto item = parts[index].toMap();
    const auto target = item["tmp"].toString();
    const auto size = item["size"].toLongLong();
    QFileInfo info(target);
    if (info.isSymLink() || info.size() > size) {
        fail("临时文件异常，请取消任务后重试");
        return;
    }
    if (info.size() == size || (job.contains("draftBase") && item.contains("localSource"))) {
        verify();
        return;
    }
    if (QStorageInfo(path("cache/downloads")).bytesAvailable() < size - info.size() + 1024LL * 1024 * 512) {
        fail("磁盘空间不足，请清理后重试");
        return;
    }
    out.setFileName(target);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Append)) {
        fail(out.errorString());
        return;
    }
    base = out.size();
    clock.start();
    setProperty("updated", QVariant());
    receivedHeaders = false;
    QNetworkRequest r{QUrl(item["url"].toString())};
    r.setTransferTimeout(45000);
    r.setRawHeader("Accept-Encoding", "identity");
    if (base)
        r.setRawHeader("Range", "bytes=" + QByteArray::number(base) + "-");
    // Apply the route to this transfer only, including automatic redirects.
    // Re-evaluate on resume and for each shard. Never reuse the previous route.
    const bool tool = property("tool").toBool();
    if (!DownloadRoute::apply(net,DownloadRoute::resolve(job.value("downloadProxyOverride"),tool),tool)) {
        fail("代理无效，请指定 HTTP 或 SOCKS5 地址和端口");
        return;
    }
    if (tool) ToolNetwork::prepare(r);
    reply = net.get(r);
    reply->setReadBufferSize(4 * 1024 * 1024);
    rate.start(base);
    phase = "下载中";
    emit changed();
    connect(reply, &QNetworkReply::readyRead, this, &Transfer::consume);
    connect(reply, &QNetworkReply::finished, this, [this, size] {
        if (!reply)
            return;
        if (reply->error() != QNetworkReply::NoError) {
            fail(property("tool").toBool() ? ToolNetwork::error(reply) : reply->errorString());
            return;
        }
        consume();
        if (!reply)
            return;
        if (!out.flush() || out.size() != size) {
            fail("接收长度不符，可以继续下载");
            return;
        }
        detach();
        verify();
    });
}
void Transfer::consume() {
    if (!reply || !reply->bytesAvailable())
        return;
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (code >= 300 && code < 400) {
        reply->readAll();
        return;
    }
    if (!receivedHeaders) {
        if (code == 200 && base) {
            if (!out.resize(0)) {
                fail(out.errorString());
                return;
            }
            base = 0;
            rate.start(0);
        }
        if (code != 200 &&
            (code != 206 ||
             !reply->rawHeader("Content-Range").startsWith("bytes " + QByteArray::number(base) + "-"))) {
            fail("镜像未返回正确的文件范围或 HTTP 状态异常");
            return;
        }
        receivedHeaders = true;
    }
    auto b = reply->readAll();
    if (out.size() + b.size() > parts[index].toMap()["size"].toLongLong() || out.write(b) != b.size()) {
        fail("文件长度异常或写入失败");
        return;
    }
    if (!property("updated").isValid() || clock.elapsed() - property("updated").toLongLong() > 220) {
        setProperty("updated", clock.elapsed());
        emit changed();
    }
}
void Transfer::verify() {
    auto item = parts[index].toMap();
    phase = "校验中";
    emit changed();
    const bool draft = job.contains("draftBase") && job.value("componentOnly").toBool();
    const bool reuse = draft && job.value("reuseDraft").toBool();
    const auto source = draft ? item.value("localSource").toString() : QString();
    const QString tmp = reuse ? source : item["tmp"].toString();
    auto *w = new QFutureWatcher<bool>(this);
    connect(w, &QFutureWatcher<bool>::finished, this, [this, w, item, tmp, reuse] {
        bool ok = w->result();
        w->deleteLater();
        if (interrupted->load())
            return;
        if (!ok) {
            if (!reuse) QFile::remove(tmp);
            fail(reuse ? "本地组件校验失败，已保留原关联" : "文件哈希不匹配，已丢弃错误分片");
            return;
        }
        done += item.value("size").toLongLong();
        ++index;
        setProperty("updated", QVariant());
        next();
    });
    w->setFuture(QtConcurrent::run([item, tmp, source, reuse, stop = interrupted] {
        // Reuse unchanged files without mutating the original package. Copy
        // off the event loop and verify the staged bytes just like a download.
        if (!source.isEmpty() && !reuse && !QFile::exists(tmp) && !QFile::copy(source,tmp)) return false;
        QFile f(tmp);
        if (f.size()!=item.value("size").toLongLong()) return false;
        if (!f.open(QIODevice::ReadOnly))
            return false;
        if (item.value("gitBlob").toString().isEmpty()) {
            QCryptographicHash hash(QCryptographicHash::Sha256);
            QByteArray block(1024 * 1024, Qt::Uninitialized);
            while (!f.atEnd()) {
                if (stop->load())
                    return false;
                const auto n = f.read(block.data(), block.size());
                if (n <= 0)
                    return false;
                hash.addData(QByteArrayView(block.constData(), n));
            }
            return hash.result().toHex() == item.value("sha256").toByteArray();
        }
        if (f.size() > 16 * 1024 * 1024)
            return false;
        auto git = QByteArray("blob ") + QByteArray::number(f.size()) + '\0' + f.readAll();
        return QCryptographicHash::hash(git, QCryptographicHash::Sha1).toHex() ==
               item.value("gitBlob").toByteArray();
    }));
}

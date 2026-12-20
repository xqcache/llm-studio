#include "VersionCache.h"
#include "engine/Registry.h"
#include <QNetworkReply>
#include <QtConcurrent/QtConcurrentRun>

using namespace Data;

VersionCache::VersionCache() : endpoint(Registry::modelEndpoint + "api/models/") {
    cooldown.setSingleShot(true);
    connect(&cooldown, &QTimer::timeout, this, &VersionCache::pump);
}

void VersionCache::observe(const QString &repo, const QString &revision) {
    if (revision.size() != 40) return;
    const auto *saved = cache.object(repo);
    if (saved && saved->revision != revision) cache.remove(repo);
    auto it = running.find(repo);
    if (it != running.end()) it->expected = revision;
}

void VersionCache::prime(const List &page) {
    if (!parser) return;
    // Each ranking page has 24 results. For large keyword searches, warm the
    // first screenful plus a margin, then let scrolling prioritize more rows.
    for (int i = 0; i < page.size(); ++i) {
        const auto item = page[i].toMap();
        const auto repo = item.value("repo").toString();
        observe(repo, item.value("cardRevision").toString());
        if (i < 24 && safeRepo(repo) && !cache.contains(repo) &&
            !running.contains(repo) && !queue.contains(repo))
            queue.append(repo);
    }
    pump();
}

void VersionCache::warm(const QString &repo) {
    if (!parser || !safeRepo(repo) || cache.contains(repo) || running.contains(repo)) return;
    queue.removeAll(repo);
    queue.prepend(repo);
    pump();
}

void VersionCache::pump() {
    while (!cooldown.isActive() && running.size() < 4 && !queue.isEmpty()) {
        const auto repo = queue.takeFirst();
        if (!running.contains(repo) && !cache.contains(repo)) start(repo, {});
    }
}

void VersionCache::inspect(const QString &repo, Callback done, bool fresh) {
    if (!safeRepo(repo) || !parser) return;
    if (fresh) cache.remove(repo);
    if (auto *saved = cache.object(repo)) {
        done(saved->files, {});
        return;
    }
    auto it = running.find(repo);
    if (it != running.end()) {
        it->listeners.append(std::move(done));
        return;
    }
    queue.removeAll(repo);
    // Reserve foreground access even when all prefetch slots are in use.
    start(repo, {std::move(done)});
}

void VersionCache::start(const QString &repo, QList<Callback> listeners) {
    QNetworkRequest req(QUrl(endpoint + repo + "?blobs=true"));
    req.setTransferTimeout(20000);
    req.setRawHeader("User-Agent", "LLM-Studio");
    req.setPriority(listeners.isEmpty() ? QNetworkRequest::LowPriority : QNetworkRequest::HighPriority);
    running.insert(repo, Request{std::move(listeners), {}});
    auto *reply = network.get(req);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 bytes, qint64) {
        if (bytes > 32 * 1024 * 1024) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, repo, reply] {
        reply->deleteLater();
        if (reply->error()) {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 429 || (status == 403 && reply->hasRawHeader("Retry-After"))) {
                const int seconds = reply->rawHeader("Retry-After").toInt();
                cooldown.start(1000 * qBound(1, seconds > 0 ? seconds : 60, 3600));
            }
            finish(repo, {{}, {}, "读取版本失败，请稍后重试"}, 0);
            return;
        }
        auto bytes = reply->readAll();
        // Account for both the response size and small entries, bounding the number of cached repos.
        const int cost = qMax(64, int(bytes.size() / 1024));
        auto *watch = new QFutureWatcher<Manifest>(this);
        connect(watch, &QFutureWatcherBase::finished, this, [this, repo, watch, cost] {
            watch->deleteLater();
            finish(repo, watch->result(), cost);
        });
        watch->setFuture(QtConcurrent::run([repo, bytes = std::move(bytes), parse = parser]() -> Manifest {
            const auto obj = QJsonDocument::fromJson(bytes).object();
            if (obj["id"].toString() != repo)
                return {{}, {}, "仓库标识不匹配"};
            const auto sha = obj["sha"].toString();
            static const QRegularExpression revision("^[a-f0-9]{40}$");
            if (!revision.match(sha).hasMatch() || !obj["siblings"].isArray())
                return {{}, {}, "仓库版本信息不完整"};
            return {sha, parse(obj), {}};
        }));
    });
}

void VersionCache::finish(const QString &repo, Manifest result, int cost) {
    auto request = running.take(repo);
    // A refresh may have observed a newer revision while an old request was in flight.
    if (result.error.isEmpty() && !request.expected.isEmpty() && result.revision != request.expected) {
        start(repo, std::move(request.listeners));
        return;
    }
    if (result.error.isEmpty() && !result.files.isEmpty())
        cache.insert(repo, new Manifest(result), cost);
    for (auto &listener : request.listeners) listener(result.files, result.error);
    pump();
}

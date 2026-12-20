#pragma once
#include "core/Data.h"
#include "engine/Registry.h"
#include <QNetworkReply>
#include <QtConcurrent/QtConcurrentRun>
#include <functional>
#include <utility>

// One independent, bounded README queue per catalog. Only run on explicit filtering.
class ModelCards : public QObject {
  public:
    static QString marker(QString repo, QString description, const QStringList &tags = {}) {
        // Ignore uploader names, negated claims and unrelated model labels.
        static const QRegularExpression label(
            R"((?:^|[^a-z0-9])(un[-_ ]?censored|abliterated|ablitereted|无审查|去审查)(?=$|[^a-z0-9]))",
            QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression negative(
            R"((?:^|[^a-z0-9])(?:not|non|no)[-_ ]+(?:(?:an?|the)[-_ ]+)?(?:un[-_ ]?censored|abliterated|ablitereted)(?=$|[^a-z0-9]))",
            QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression negatedChinese(
            R"((?:不是|并非|非|不属于|不支持)(?:无审查|去审查))");
        description.remove(negatedChinese);
        repo.remove(negatedChinese);
        auto name = repo.section('/', -1);
        name.replace(negative, " ");
        auto match = label.match(name);
        if (match.hasMatch()) return "仓库名 · " + match.captured(1);
        for (auto tag : tags) {
            tag.remove(negatedChinese);
            tag.replace(negative, " ");
            match = label.match(tag);
            if (match.hasMatch()) return "仓库标签 · " + match.captured(1);
        }
        description.replace(negative, " ");
        match = label.match(description);
        return match.hasMatch() ? "模型说明 · " + match.captured(1) : QString();
    }

    // Reuse both positive and negative README matches, never connection errors.
    void annotate(QVariantMap &item, const QJsonObject &metadata, const QStringList &tags = {}) {
        const QString repo = item.value("repo").toString();
        const auto revision = metadata["sha"].toString(metadata["lastModified"].toString());
        item["parameterScale"] = Data::parameterScale(repo);
        item["cardRevision"] = revision;
        item["marker"] = marker(repo, metadata["description"].toString(), tags);
        if (item.value("marker").toString().isEmpty()) {
            const auto *saved = cache.object(repo);
            if (saved && saved->revision == revision && !saved->expiry.hasExpired()) {
                item["marker"] = saved->label;
                item["checked"] = true;
            }
        }
    }

    ModelCards() {
        cooldown.setSingleShot(true);
        refresh.setSingleShot(true);
        refresh.setInterval(100);
        connect(&refresh, &QTimer::timeout, this, [this] { notify(); });
    }
    bool coolingDown() const { return cooldown.isActive(); }
    bool busy() const { return parsing || !jobs.isEmpty() || !queue.isEmpty(); }
    ~ModelCards() override { stop(); }
    void stop() {
        ++generation;
        parsing = 0;
        cooldown.stop();
        cooldown.disconnect(this);
        retried.clear();
        refresh.stop();
        changed = {};
        queue.clear();
        const auto pending = std::exchange(jobs, {});
        for (auto *reply : pending) {
            reply->disconnect(this);
            reply->abort();
            reply->deleteLater();
        }
    }

    void start(QVariantList &items, QString owner, bool retry, std::function<void()> onChanged) {
        owner = owner.trimmed();
        // Appending a ranking page must not abort in-flight README checks.
        const bool extend = busy() && !retry && &items == source && owner == currentOwner &&
                            items.size() >= queuedThrough;
        if (!extend) {
            stop();
            source = &items;
            currentOwner = owner;
            queuedThrough = 0;
            connect(&cooldown, &QTimer::timeout, this, [this, &items] {
                fetch(items);
                notify();
            });
        }
        changed = std::move(onChanged);
        const int first = std::exchange(queuedThrough, int(items.size()));
        for (int i = first; i < items.size(); ++i) {
            const auto item = items.at(i).toMap();
            const auto repo = item.value("repo").toString();
            if (!Data::safeRepo(repo) || (!owner.isEmpty() && repo.section('/', 0, 0).compare(owner, Qt::CaseInsensitive)))
                continue;
            if (item.value("marker").toString().isEmpty() && !item.value("checked").toBool() &&
                (retry || !item.value("failed").toBool()))
                queue.append(i);
        }
        fetch(items);
    }

  private:
    friend class DownloadTest;
    struct Match {
        QString revision, label;
        QDeadlineTimer expiry{15 * 60 * 1000};
    };
    QCache<QString, Match> cache{1024};
    QString endpoint = Registry::modelEndpoint;
    QNetworkAccessManager network;
    QSet<QNetworkReply *> jobs;
    QList<int> queue;
    quint64 generation = 0;
    int parsing = 0, queuedThrough = 0;
    const QVariantList *source = nullptr;
    QString currentOwner;
    QTimer refresh, cooldown;
    QSet<int> retried;
    std::function<void()> changed;
    void notify() {
        refresh.stop();
        if (auto callback = changed) callback();
    }
    void finish(QVariantList &items, int i, const QString &repo, bool checked, const QString &label = {}) {
        auto item = items.value(i).toMap();
        if (item.value("repo") == repo) {
            if (checked) {
                item["marker"] = label;
                cache.insert(repo, new Match{item.value("cardRevision").toString(), label});
            }
            item["checked"] = checked;
            item["failed"] = !checked;
            items[i] = item;
        }
        fetch(items);
        if (!busy()) notify();
        else if (!refresh.isActive()) refresh.start();
    }
    void fetch(QVariantList &items) {
        if (cooldown.isActive()) return;
        // Bound both outstanding downloads and buffered work on the global thread pool.
        while (jobs.size() + parsing < 6 && !queue.isEmpty()) {
            const int i = queue.takeFirst();
            const auto repo = items.at(i).toMap().value("repo").toString();
            QNetworkRequest request{QUrl(endpoint + repo + "/raw/main/README.md")};
            request.setTransferTimeout(12000);
            auto *r = network.get(request);
            jobs.insert(r);
            connect(r, &QNetworkReply::readyRead, r, [r] {
                if (r->bytesAvailable() > 1024 * 1024) r->abort();
            });
            connect(r, &QNetworkReply::finished, this, [this, &items, i, repo, r] {
                r->deleteLater();
                jobs.remove(r);
                const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                // An individual inaccessible repository must not discard the remaining search.
                const auto delay = r->rawHeader("Retry-After");
                if (code == 429 || (code == 403 && !delay.isEmpty())) {
                    bool numeric = false;
                    qint64 seconds = delay.toLongLong(&numeric);
                    if (!numeric) {
                        const auto date = QDateTime::fromString(QString::fromLatin1(delay), Qt::RFC2822Date);
                        seconds = date.isValid() ? QDateTime::currentDateTimeUtc().secsTo(date) : 30;
                    }
                    const bool retry = !retried.contains(i);
                    if (retry) {
                        retried.insert(i);
                        queue.append(i);
                        auto item = items.at(i).toMap();
                        item.remove("failed");
                        items[i] = item;
                    }
                    if (!queue.isEmpty()) {
                        const int wait = int(qBound(qint64(1), seconds, qint64(86400))) * 1000;
                        cooldown.start(qMax(wait, cooldown.remainingTime()));
                    }
                    if (retry) {
                        if (!refresh.isActive()) refresh.start();
                        return;
                    }
                }
                if (code != 200 || r->error() != QNetworkReply::NoError ||
                    r->header(QNetworkRequest::ContentTypeHeader).toString().startsWith("text/html") ||
                    r->bytesAvailable() > 1024 * 1024) {
                    finish(items, i, repo, code == 404);
                    return;
                }
                ++parsing;
                auto *watcher = new QFutureWatcher<QString>(this);
                connect(watcher, &QFutureWatcher<QString>::finished, this,
                        [this, &items, watcher, i, repo, batch = generation] {
                    watcher->deleteLater();
                    if (generation != batch) return;
                    --parsing;
                    finish(items, i, repo, true, watcher->result());
                });
                watcher->setFuture(QtConcurrent::run([repo, bytes = r->readAll()] {
                    return marker(repo, QString::fromUtf8(bytes));
                }));
            });
        }
    }
};

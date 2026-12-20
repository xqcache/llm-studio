#pragma once
#include "core/Data.h"
#include "engine/Registry.h"
#include <QNetworkReply>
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

    bool busy() const { return !jobs.isEmpty() || !queue.isEmpty(); }
    ~ModelCards() override { stop(); }
    void stop() {
        queue.clear();
        const auto pending = std::exchange(jobs, {});
        for (auto *reply : pending) {
            reply->disconnect(this);
            reply->abort();
            reply->deleteLater();
        }
    }

    void start(QVariantList &items, QString owner, bool retry, std::function<void()> changed) {
        stop();
        owner = owner.trimmed();
        for (int i = 0; i < items.size() && queue.size() < 20; ++i) {
            const auto item = items.at(i).toMap();
            const auto repo = item.value("repo").toString();
            if (!Data::safeRepo(repo) || (!owner.isEmpty() && repo.section('/', 0, 0).compare(owner, Qt::CaseInsensitive)))
                continue;
            if (item.value("marker").toString().isEmpty() && !item.value("checked").toBool() &&
                (retry || !item.value("failed").toBool()))
                queue.append(i);
        }
        fetch(items, changed);
    }

  private:
    QNetworkAccessManager network;
    QSet<QNetworkReply *> jobs;
    QList<int> queue;
    void fetch(QVariantList &items, std::function<void()> changed) {
        while (jobs.size() < 3 && !queue.isEmpty()) {
            const int i = queue.takeFirst();
            const auto repo = items.at(i).toMap().value("repo").toString();
            QNetworkRequest request{QUrl(Registry::modelEndpoint + repo + "/raw/main/README.md")};
            request.setTransferTimeout(12000);
            auto *r = network.get(request);
            jobs.insert(r);
            QObject::connect(r, &QNetworkReply::readyRead, r, [r] {
                if (r->bytesAvailable() > 1024 * 1024) r->abort();
            });
            QObject::connect(r, &QNetworkReply::finished, this, [this, &items, changed, i, repo, r] {
                r->deleteLater();
                jobs.remove(r);
                const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                auto item = items.value(i).toMap();
                const bool ok = code == 200 && r->error() == QNetworkReply::NoError &&
                    !r->header(QNetworkRequest::ContentTypeHeader).toString().startsWith("text/html") &&
                    r->bytesAvailable() <= 1024 * 1024;
                if (item.value("repo") == repo) {
                    if (ok) item["marker"] = marker(repo, QString::fromUtf8(r->readAll()));
                    item["checked"] = ok || code == 404;
                    item["failed"] = !item["checked"].toBool();
                    items[i] = item;
                }
                if (code == 429 || code == 403) queue.clear();
                fetch(items, changed);
                changed();
            });
        }
    }
};

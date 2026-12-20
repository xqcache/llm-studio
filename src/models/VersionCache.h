#pragma once
#include "core/Data.h"
#include <functional>

// Session-local repository manifests. Only explicit inspection opens the version picker.
class VersionCache final : public QObject {
  public:
    using Parser = QVariantList (*)(const QJsonObject &);
    using Callback = std::function<void(QVariantList, QString)>;
    explicit VersionCache();
    void configure(Parser parse) { parser = parse; }
    void prime(const QVariantList &page);
    void warm(const QString &repo);
    QVariantList cached(const QString &repo) const {
        const auto *saved = cache.object(repo);
        return saved ? saved->files : QVariantList{};
    }
    bool contains(const QString &repo) const { return cache.contains(repo); }
    void inspect(const QString &repo, Callback done, bool fresh = false);
    void observe(const QString &repo, const QString &revision);
    void clearQueue() { queue.clear(); }

  private:
    friend class DownloadTest;
    friend class StudioUi;
    friend struct TestWindow;
    struct Manifest {
        QString revision;
        QVariantList files;
        QString error;
    };
    struct Request {
        QList<Callback> listeners;
        QString expected;
    };
    Parser parser = nullptr;
    QCache<QString, Manifest> cache{32 * 1024};
    QHash<QString, Request> running;
    QStringList queue;
    QString endpoint;
    QTimer cooldown;
    QNetworkAccessManager network;
    void pump();
    void start(const QString &repo, QList<Callback> listeners);
    void finish(const QString &repo, Manifest result, int cost);
};

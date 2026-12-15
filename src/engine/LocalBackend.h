#pragma once
#include <QNetworkRequest>
#include <QStringList>
#include <QVariantMap>

struct LocalBackend {
    QString id, tool, name, model, root, modelDir, error;
    QVariantMap entry, parameters;
    QUrl api, health;
    QByteArray apiKey;
    int context = 524288;
    bool vision = true;

    static QString home();
    static QString runtime();
    static QList<LocalBackend> configured();
    static int supervise(const QString &id);
    QString toolId() const { return tool; }
    bool saveProfile(int context, const QVariantMap &draft) const;
    QStringList workerArguments(const QString &first, const QString &projector) const;
    bool localAddress() const;
    QString channel() const;
    QString log() const;
    bool localWorker() const;
    QString workerPath() const;
    QString launchProblem() const;
    bool canLaunch() const;
    bool textOnly() const;
    QUrl endpoint(const QString &resource) const;
    QNetworkRequest request(const QUrl &url, int timeout) const;
};

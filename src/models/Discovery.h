#pragma once
#include "ModelCards.h"
#include "VersionCache.h"

// A session-local feed. Repository inspection and downloads stay in the respective catalog.
class Discovery final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList picks MEMBER picks CONSTANT)
    Q_PROPERTY(bool active MEMBER active NOTIFY changed)
    Q_PROPERTY(bool latest MEMBER latest NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool more READ more NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString updated READ updated NOTIFY changed)
    Q_PROPERTY(bool refreshing READ refreshing NOTIFY changed)
  public:
    Discovery(bool images, QVariantList &rows, ModelCards &cards);
    VersionCache versions;
    Q_INVOKABLE void warmVersion(const QString &repo) { versions.warm(repo); }
    void loadPicks(bool directories = false);
    void leave();
    bool browsing() const { return active; }
    bool loading() const { return active && rankings[latest].pending; }
    bool more() const { return active && !rankings[latest].cursor.isEmpty(); }
    QString error() const { return active ? rankings[latest].error : QString(); }
    QString updated() const { return rankings[latest].updated.toString("HH:mm"); }
    bool refreshing() const { return loading() && rankings[latest].replace && rankings[latest].ready; }
    Q_INVOKABLE void ensure();
    Q_INVOKABLE void selectOrder(bool recent);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void next();

  signals:
    void changed();
    void reset();
    void appending();
    void loaded();

  private:
    friend class StudioUi;
    friend class DownloadTest;
    friend struct TestWindow;
    bool images, active = true, latest = false, started = false;
    QVariantList &rows;
    QVariantList picks;
    ModelCards &cards;
    struct Ranking {
        QVariantList items;
        QString cursor, error;
        QSet<QString> visited;
        QTime updated;
        bool ready = false, replace = true;
        QNetworkReply *pending = nullptr;
    };
    Ranking rankings[2];
    QNetworkAccessManager network;
    QString endpoint = Registry::modelEndpoint + "api/models";
    void saveRows();
    void fetch(bool replace);
};

#pragma once
#include "ModelCards.h"
#include "VersionCache.h"

// A session-local feed. Repository inspection and downloads stay in the respective catalog.
class Discovery final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QStringList scales READ scales NOTIFY scalesChanged)
    Q_PROPERTY(QStringList authors READ authors NOTIFY authorsChanged)
    Q_PROPERTY(int scopedCount READ scopedCount NOTIFY countsChanged)
    Q_PROPERTY(int uncheckedCount READ uncheckedCount NOTIFY countsChanged)
    Q_PROPERTY(int failedCount READ failedCount NOTIFY countsChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY countsChanged)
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
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : shown.size(); }
    QHash<int,QByteArray> roleNames() const override { return {{Qt::UserRole, "record"}}; }
    QVariant data(const QModelIndex &index, int role) const override;
    QStringList scales() const { return availableScales; }
    QStringList authors() const { return owners; }
    int scopedCount() const { return scoped; }
    int totalCount() const { return total; }
    int uncheckedCount() const { return unchecked; }
    int failedCount() const { return failed; }
    Q_INVOKABLE QVariantList candidates() const { return shown; }
    Q_INVOKABLE void setFilter(QString owner, int policy, QString scale = {});
    Q_INVOKABLE void setScrolling(bool moving);
    void syncResults();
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
    Q_INVOKABLE void next(int screenSize = 24);
    void cancelPaging();

  signals:
    void changed();
    void authorsChanged();
    void scalesChanged();
    void countsChanged();
    void reset();
    void loaded();

  private:
    friend class StudioUi;
    friend class DownloadTest;
    friend struct TestWindow;
    bool images, active = true, latest = false, started = false;
    QVariantList &rows;
    QVariantList picks;
    ModelCards &cards;
    QString author, selectedScale;
    QStringList availableScales;
    int policy = 0, total = 0, scoped = 0, unchecked = 0, failed = 0;
    QStringList owners;
    QVariantList shown;
    QList<int> positions;
    void updateView(bool reset, bool tailOnly = false);
    bool scrolling = false, deferred = false;
    void publish(bool switching);
    bool publishing = false;
    struct Ranking {
        QVariantList items;
        QString cursor, error;
        QSet<QString> visited;
        int remaining = 0, startRow = 0, target = 24;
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

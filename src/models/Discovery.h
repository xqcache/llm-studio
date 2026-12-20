#pragma once
#include "ModelCards.h"

// A session-local feed. Repository inspection and downloads stay in the respective catalog.
class Discovery final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList picks MEMBER picks CONSTANT)
    Q_PROPERTY(bool active MEMBER active NOTIFY changed)
    Q_PROPERTY(bool latest MEMBER latest NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool more READ more NOTIFY changed)
    Q_PROPERTY(QString error MEMBER error NOTIFY changed)
  public:
    Discovery(bool images, QVariantList &rows, ModelCards &cards);
    void loadPicks(bool directories = false);
    void leave();
    bool browsing() const { return active; }
    bool loading() const { return pending != nullptr; }
    bool more() const { return !cursor.isEmpty(); }
    Q_INVOKABLE void ensure();
    Q_INVOKABLE void refresh(bool recent);
    Q_INVOKABLE void next();

  signals:
    void changed();
    void reset();
    void appending();
    void loaded();

  private:
    friend class StudioUi;
    friend struct TestWindow;
    bool images, active = true, latest = false, started = false;
    QVariantList &rows;
    QVariantList picks;
    ModelCards &cards;
    QNetworkAccessManager network;
    QNetworkReply *pending = nullptr;
    QString endpoint = Registry::modelEndpoint + "api/models";
    QString cursor, error;
    QSet<QString> visited;
    void cancel();
    void fetch();
};

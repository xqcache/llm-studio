#pragma once
#include "ChatSession.h"
#include "daemon/Protocol.h"

// Only explicitly managed workers use this session. External endpoints keep their own connection.
class DaemonSession final : public ChatSession {
    Q_OBJECT
    Q_PROPERTY(QVariantList instances READ instances NOTIFY servicesChanged)
    Q_PROPERTY(int gatewayPort READ gatewayPort NOTIFY servicesChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY servicesChanged)
    Q_PROPERTY(bool loginEnabled READ loginEnabled NOTIFY loginChanged)
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QString selection READ selection NOTIFY servicesChanged)
    Q_PROPERTY(QString warning READ warning NOTIFY servicesChanged)
    using Map = Data::Map;
    QVariantList rows;
    Map selected, memoryRetry;
    int port = 0;
    bool checking = false, pendingAction = false;
    QString error;
    QTimer poll;
    QPointer<QFutureWatcher<Map>> validating;
    void apply(const Map &report);
    void issue(Map request);
    QNetworkReply *recognize(const QString &prompt,const QByteArray &image) override;
    void postChat(QNetworkRequest request, QByteArray body) override;
  public:
    DaemonSession();
    ~DaemonSession() override;
    QVariantList instances() const { return rows; }
    int gatewayPort() const { return port; }
    bool busy() const { return pendingAction; }
    bool available() const;
    bool loginEnabled() const;
    Q_INVOKABLE void setLoginEnabled(bool enable);
    QString warning() const { return error; }
    QString selection() const { return selected.value("generation").toString(); }
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void serve(QString model, QString engine, int context);
    Q_INVOKABLE void confirmMemory(QString token);
    Q_INVOKABLE void stopInstance(QString generation);
    Q_INVOKABLE void gateway(bool enable);
    Q_INVOKABLE bool select(QString generation);
  signals:
    void loginChanged();
    void servicesChanged();
    void notice(QString text);
    void memoryWarning(QString text, QString token);
};

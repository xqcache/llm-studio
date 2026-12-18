#pragma once
#include "network/Transfer.h"
#include "Registry.h"
class Tools : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString platform READ platform CONSTANT)
    Q_PROPERTY(QVariantList engines READ engines NOTIFY changed)
    Q_PROPERTY(bool busy MEMBER busy NOTIFY changed)
    Q_PROPERTY(QString status MEMBER status NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
  public:
    explicit Tools(QObject *p = nullptr);
    QString platform() const;
    QVariantList engines() const;
    double progress() const;
    Q_INVOKABLE void check(int row);
    Q_INVOKABLE void interruptForExit();
    Q_INVOKABLE void variant(int row, int index);
    Q_INVOKABLE void install(int row, bool rollback);
    Q_INVOKABLE void notes(int row);
  signals:
    void changed();
    void message(QString msg);

  private:
    const QList<ToolSpec> &specs = Registry::tools;
    QMap<QString, QVariantMap> releases;
#ifdef Q_OS_WIN
    void windowsTool(int row, const QString &action);
    QMap<QString, int> variants;
    QPointer<QProcess> installer;
    std::unique_ptr<QTemporaryDir> workspace;
#endif
    int activeRow = -1;
    QNetworkAccessManager net;
    bool busy = false;
    qint64 bytes = 0, total = 0;
    QString status;
    void finish(QString msg);
    void llamaPage(ToolSpec spec, QString tag, QVariantMap marker = {});
    void acceptLlama(ToolSpec spec, QVariantMap match, const QVariantMap &marker);
    void fromReleasePage(ToolSpec spec);
    void checkRelease(ToolSpec spec, const QVariantMap &marker = {}, const QString &pinned = {});
    void stage(ToolSpec spec, QString archive, bool rollback);
};

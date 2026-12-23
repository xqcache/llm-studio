#pragma once
#include "network/Transfer.h"
#include "Registry.h"
class Tools : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString platform READ platform CONSTANT)
    Q_PROPERTY(QVariantList engines READ engines NOTIFY changed)
    Q_PROPERTY(bool busy MEMBER busy NOTIFY changed)
    Q_PROPERTY(QString status MEMBER status NOTIFY changed)
    Q_PROPERTY(QVariantList jobs READ jobs CONSTANT)
    Q_PROPERTY(bool paused READ isPaused NOTIFY changed)
    Q_PROPERTY(bool downloading READ downloading NOTIFY changed)
    Q_PROPERTY(double speed READ speed NOTIFY progressChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
  public:
    explicit Tools(QObject *p = nullptr);
    QVariantList jobs() const {
        QVariantList list;
        for (auto *w : workers) list << QVariant::fromValue(w);
        return list;
    }
    bool isPaused() const { return paused; }
    bool downloading() const { return bool(archive); }
    Q_INVOKABLE void pause();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void cancel();
    QString platform() const;
    QVariantList engines() const;
    double progress() const;
    qint64 downloadedBytes() const { return bytes; }
    qint64 totalBytes() const { return total; }
    double speed() const { return rate.value; }
    Q_INVOKABLE void check(int row, QString route = QString());
    Q_INVOKABLE void interruptForExit();
    Q_INVOKABLE void variant(int row, int index);
    Q_INVOKABLE void install(int row, bool rollback, QString route = QString());
    Q_INVOKABLE void notes(int row);
  signals:
    void changed();
    void progressChanged();
    void message(QString msg);

  private:
    friend class StudioUi;
    Tools(QObject *p, int row);
    QList<Tools *> workers;
    int workerRow = -1;
    QPointer<QNetworkReply> payload;
    std::unique_ptr<QTemporaryFile> archive;
    DownloadRate rate;
    QUrl source;
    bool paused = false;
    void requestPackage();
    void stopReply();
    void downloadError(QString error);
    void download(QUrl url);
    const QList<ToolSpec> &specs = Registry::tools;
    QMap<QString, QVariantMap> releases;
#ifdef Q_OS_WIN
    void githubRequest(const QJsonObject &request);
    QString helperError;
    void windowsTool(int row, const QString &action);
    QMap<QString, int> variants;
    QPointer<QProcess> installer;
    std::unique_ptr<QTemporaryDir> workspace;
#endif
    int activeRow = -1;
    QNetworkAccessManager net;
    std::unique_ptr<QLockFile> engineLease;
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

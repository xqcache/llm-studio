#pragma once
#include "core/Data.h"
#include <QtNetwork>
#include <atomic>
#include <memory>
// Sample bytes actually written, excluding the part already present on disk.
class DownloadRate {
    QElapsedTimer elapsed;
    qint64 previous = 0;
  public:
    QTimer timer;
    double value = 0;
    void start(qint64 offset) {
        previous = offset;
        elapsed.start();
        value = 0;
        timer.start(1000);
    }
    void sample(qint64 bytes) {
        value = qMax<qint64>(0, bytes - previous) * 1000.0 / qMax<qint64>(1, elapsed.restart());
        previous = bytes;
    }
    void stop() { timer.stop(); value = 0; }
};
class Transfer : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap status READ status NOTIFY changed)
    Q_PROPERTY(QVariantList tasks READ tasks NOTIFY tasksChanged)
  public:
    QVariantList tasks() const;
    bool contains(const QString &id) const;
    Q_INVOKABLE void interruptAll();
    friend class Library;
    // Mirror jobs owned by modelisled without opening their files locally.
    void synchronize(const QVariantList &rows, std::function<void(QString, QString)> control);
    friend class DownloadTest;
    explicit Transfer(QObject *p = nullptr);
    QVariantMap status() const;
    bool busy() const { return !job.isEmpty() || !others.isEmpty(); }
    QString modelId() const { return Data::idOf(job); }
    void begin(QVariantMap model, QVariantList files, bool paused = false);
    void reconnectModel();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void interruptForExit();
    void complete(bool ok, const QString &why = {});
  signals:
    void changed();
    void tasksChanged();
    void message(QString text);
    void validated(QVariantMap model, QVariantList staged);

  private:
    QList<Transfer *> others;
    QNetworkAccessManager net;
    QPointer<QNetworkReply> reply;
    QFile out;
    QElapsedTimer clock;
    QString phase, problem;
    QVariantMap job;
    std::function<void(QString, QString)> remote;
    QVariantList parts;
    qint64 total = 0, done = 0, base = 0;
    int index = 0;
    DownloadRate rate;
    bool receivedHeaders = false;
    std::shared_ptr<std::atomic_bool> interrupted = std::make_shared<std::atomic_bool>(false);
    void next();
    void consume();
    void verify();
    void fail(QString msg);
    void detach();
};

#pragma once
#include "LocalBackend.h"
#include <QtCore>
#include <QNetworkAccessManager>

class LocalInference : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString detail MEMBER detail NOTIFY changed)
    Q_PROPERTY(QString capability MEMBER capability NOTIFY changed)
    Q_PROPERTY(bool ready MEMBER ready NOTIFY changed)
    Q_PROPERTY(bool images MEMBER images NOTIFY changed)
    Q_PROPERTY(bool generating READ generating NOTIFY responseChanged)
    Q_PROPERTY(QString transcript MEMBER transcript NOTIFY responseChanged)
    Q_PROPERTY(QString question MEMBER question NOTIFY responseChanged)
    Q_PROPERTY(QString answer MEMBER answer NOTIFY responseChanged)
    Q_PROPERTY(QString reasoning MEMBER reasoning NOTIFY responseChanged)
    Q_PROPERTY(QString result MEMBER result NOTIFY responseChanged)

  public:
    LocalInference();
    bool generating() const { return stream != nullptr; }
    Q_INVOKABLE bool send(QString prompt, QUrl image);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void clear();

  signals:
    void changed();
    void launchFailed(QString reason);
    void responseChanged();

  private:
    friend class Studio;
    bool canSelect() const { return !managed && !starting && !stopping && !requested && !generating(); }
    void select(int index);
    void launch();
    bool stop();
    const LocalBackend &backend() const { return backends[selected]; }
    void poll();
    void status(QString reason, bool available = false, int context = 0, bool vision = false);
    void consume(QNetworkReply *reply);
    void visionResult(QString error);
    void reload();
    bool contact(bool stop = false) const;
    QList<LocalBackend> backends = LocalBackend::configured();
    QNetworkAccessManager network;
    QNetworkReply *probe = nullptr, *stream = nullptr;
    QTimer timer;
    QElapsedTimer transition;
    int selected = 0;
    bool ready = false, managed = false, starting = false, stopping = false, requested = false, images = false;
    bool visionRejected = false, visionVerified = false, imageTurn = false;
    QString detail, capability, transcript, question, answer, reasoning, result;
    QByteArray pending;
    bool done = false, completed = false;
    QJsonArray conversation;
    QJsonObject turn;
};

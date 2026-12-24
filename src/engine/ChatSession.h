#pragma once
#include <QtNetwork>
#include <QtCore>
#include <QNetworkAccessManager>

class ChatSession : public QObject {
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
    Q_PROPERTY(QVariantList archives MEMBER archives NOTIFY archivesChanged)
    Q_PROPERTY(QString activeChat MEMBER activeChat NOTIFY archivesChanged)
    Q_PROPERTY(QString result MEMBER result NOTIFY responseChanged)

  public:
    bool generating() const { return stream != nullptr || bool(queuedChat); }
    Q_INVOKABLE QString renderedChat();
    Q_INVOKABLE bool pasteImage();
    Q_INVOKABLE void discardPaste() { pastedPng.clear(); }
    bool attachMimeImage(const QMimeData &data);
    Q_INVOKABLE bool send(QString prompt, QUrl image);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void clear();
    Q_INVOKABLE void newChat();
    Q_INVOKABLE void openChat(int index);

  signals:
    void imagePasted(QUrl attachment, QUrl preview);
    void resetComposer();
    void changed();
    void launchFailed(QString reason);
    void responseChanged();
    void archivesChanged();

  protected:
    friend class Studio;
    friend class Documents;
    bool pageActive = false;
    std::function<void()> queuedChat;
    virtual QNetworkReply *recognize(const QString &prompt,const QByteArray &image);
    virtual void postChat(QNetworkRequest request, QByteArray body);
    void setArchive(const QString &engine, const QString &model);
    QVariantList archives;
    QString activeChat, archiveEngine, archiveModel;
    QNetworkAccessManager network;
    QNetworkReply *stream = nullptr;
    QNetworkRequest chatRequest;
    QString chatModel;
    QVariantMap chatParameters;
    bool ready = false, images = false;
    void consume(QNetworkReply *reply);
    void visionResult(QString error);
    static QString replyError(QNetworkReply *, const QJsonObject &);
    bool visionRejected = false, visionVerified = false, imageTurn = false;
    QString detail, capability, transcript, question, answer, reasoning, result;
    void appendHistory(bool assistant, const QString &text);
    QList<QPair<bool,QString>> unrendered;
    QString renderedHistory;
    QByteArray pending, pastedPng;
    bool done = false, completed = false;
    QJsonArray conversation;
    QJsonObject turn;
};

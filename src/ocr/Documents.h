#pragma once
#include <QImage>
#include <QtNetwork>

class ChatSession;
struct ScanPage {
    QString file, title, status, original, text;
    int number = 0, count = 1, rotation = 0;
    bool dirty = false, gray = false, contrast = false, straighten = false;
    QRectF crop;
    QImage clipboard;
    QUrl thumbnail;
    bool thumbRequested = false;
    QImage render(int dpi, QString *layer = nullptr) const;
};

class Documents : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList pages READ pages NOTIFY changed)
    Q_PROPERTY(int index READ index NOTIFY selected)
    Q_PROPERTY(QUrl preview MEMBER preview NOTIFY selected)
    Q_PROPERTY(QString text READ text NOTIFY resultChanged)
    Q_PROPERTY(QString html READ html NOTIFY resultChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool paused MEMBER paused NOTIFY changed)
    Q_PROPERTY(bool dirty READ dirty NOTIFY changed)
    Q_PROPERTY(QString status MEMBER status NOTIFY changed)
    Q_PROPERTY(QVariantMap options MEMBER options NOTIFY preferences)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
  public:
    explicit Documents(ChatSession *session, ChatSession *shared = nullptr);
    QVariantList pages() const;
    int index() const { return current; }
    QString text() const { return current < 0 ? QString() : items[current].text; }
    QString html() const;
    bool dirty() const;
    bool busy() const { return reply || !queue.isEmpty(); }
    double progress() const { return total ? double(total - queue.size() - int(bool(reply))) / total : 0; }
    Q_INVOKABLE void add(QList<QUrl> urls);
    Q_INVOKABLE bool paste();
    Q_INVOKABLE void requestThumb(int i);
    Q_INVOKABLE void select(int i);
    Q_INVOKABLE void remove(bool all);
    Q_INVOKABLE void transform(QString key, QRectF box = {});
    Q_INVOKABLE void edit(QString value);
    Q_INVOKABLE void restore();
    Q_INVOKABLE void prefer(QString key, QVariant value);
    Q_INVOKABLE void start(QString scope, QString range);
    Q_INVOKABLE void pause();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void copy();
    Q_INVOKABLE QUrl destination(QString ext) const;
    Q_INVOKABLE void save(QUrl target, QString ext, bool batch, bool split, bool overwrite);
  signals:
    void changed();
    void selected();
    void resultChanged();
    void preferences();
    void conflict(QString message);

  private:
    ChatSession *desktop, *background, *chat;
    QList<ScanPage> items;
    QList<int> queue;
    int current = -1, active = -1, total = 0, serial = 0;
    bool paused = false;
    QString status, model;
    QUrl endpoint;
    int generation = 0;
    bool preparing = false;
    void submit(int i, const QString &layer, const QByteArray &jpeg, const QUrl &thumb);
    QUrl preview;
    QVariantMap options, job;
    QNetworkReply *reply = nullptr;
    void notify(QString message);
    void next();
    void complete(int i, QString value, QString error = {});
    void releaseChat();
    void updatePreview();
    int dpi() const;
};

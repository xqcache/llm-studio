#pragma once
#include "network/Transfer.h"
class Library : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList models READ models NOTIFY changed)
    Q_PROPERTY(QVariantList results MEMBER hits NOTIFY searchChanged)
    Q_PROPERTY(QVariantList variants MEMBER options NOTIFY variantsChanged)
    Q_PROPERTY(QString notice MEMBER notice NOTIFY noticeChanged)
    Q_PROPERTY(bool busy MEMBER waiting NOTIFY noticeChanged)
    Q_PROPERTY(QVariantMap updates MEMBER updates NOTIFY changed)
  public:
    explicit Library(QObject *p = nullptr);
    QVariantList models() const { return external + items; }
    QVariantMap find(const QString &id) const;
    Q_INVOKABLE void search(QString query);
    Q_INVOKABLE void inspect(QString repo);
    Q_INVOKABLE void check(QString id);
    Q_INVOKABLE void verify(QString id);
    Q_INVOKABLE void install(int index, bool vision, int projector = 0, bool draft = false);
    Q_INVOKABLE void update(QString id);
    Q_INVOKABLE void remove(QString id);
    Q_INVOKABLE qint64 bytesToRemove(QString id) const;
    Transfer transfer;
  signals:
    void message(QString text);
    void changed();
    void searchChanged();
    void variantsChanged();
    void noticeChanged();
    void showVariants();

  private:
    QNetworkAccessManager net;
    QVariantList external, items, hits, options;
    QVariantMap updates;
    QString notice;
    bool waiting = false;
    void note(QString s, bool pending = false);
    void get(QString url, std::function<void(QJsonDocument)> done);
    void commit(QVariantMap m, QVariantList files);
    void prepare(QVariantMap m);
    bool registered(const QString &relative, QString except = {}) const;
    void fetchDraft(QVariantMap m, QVariantList files);
};

#pragma once
#include "network/Transfer.h"
#include "Discovery.h"
class Library : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool submitting READ submitting NOTIFY submittingChanged)
    Q_PROPERTY(bool sharedDownloads READ sharedDownloads CONSTANT)
    Q_PROPERTY(QObject *feed READ feed CONSTANT)
    Q_PROPERTY(QVariantList models READ models NOTIFY changed)
    Q_PROPERTY(bool checkingCards READ checkingCards NOTIFY cardProgress)
    Q_PROPERTY(bool cardsCoolingDown READ cardsCoolingDown NOTIFY cardProgress)
    Q_PROPERTY(bool hasPrevious READ hasPrevious NOTIFY searchCompleted)
    Q_PROPERTY(QString searchAuthor MEMBER searchAuthor NOTIFY searchCompleted)
    Q_PROPERTY(QString searchTerm MEMBER searchTerm NOTIFY searchCompleted)
    Q_PROPERTY(QVariantList results MEMBER hits NOTIFY searchChanged)
    Q_PROPERTY(QVariantList variants MEMBER options NOTIFY variantsChanged)
    Q_PROPERTY(QString notice MEMBER notice NOTIFY noticeChanged)
    Q_PROPERTY(bool busy MEMBER waiting NOTIFY noticeChanged)
    Q_PROPERTY(QVariantMap updates MEMBER updates NOTIFY changed)
    Q_PROPERTY(QVariantList drafts READ drafts NOTIFY draftsChanged)
    Q_PROPERTY(QVariantMap draftPreview READ draftPreview NOTIFY draftsChanged)
    Q_PROPERTY(QVariantMap draftMatches READ draftMatches NOTIFY draftsChanged)
    Q_PROPERTY(QString catalogStatus MEMBER catalogStatus NOTIFY draftsChanged)
  public:
    QObject *feed() { return &discovery; }
    QVariantMap draftMatches() const;
    Q_INVOKABLE void refreshCatalog();
    Q_INVOKABLE void syncDraft(QString id, QString route = QString());
    static QVariantMap matchDraft(const QVariantMap &model, const QVariantList &catalog);
    QVariantList drafts() const;
    QVariantMap draftPreview() const { return preview; }
    Q_INVOKABLE void inspectDraft(QString repo);
    Q_INVOKABLE QVariantList draftEngines() const;
    Q_INVOKABLE void findDraftSources(QString id,QString engine,QString query,bool offline=false);
    Q_INVOKABLE void useDraftSource(QString id,QVariantMap row,QString route=QString());
    Q_INVOKABLE void searchDrafts(QString query);
    Q_INVOKABLE void installDraft(QString route = QString());
    Q_INVOKABLE void verifyDraft(QString folder);
    Q_INVOKABLE QString draftFolder(QVariantMap model, QString engine) const;
    Q_INVOKABLE void unlinkDraft(QString id,QString engine);
    void bindDraft(QString id,QString folder,QString engine="splash");
    Q_INVOKABLE void removeDraft(QString folder);
    Q_INVOKABLE void refreshDrafts() { emit draftsChanged(); }
    Q_INVOKABLE QString suggestedDraft(QString family) const;
    static QVariantMap draftPackage(const QVariantMap &metadata, const QString &repo, QString folder = {});
    static bool draftReady(const QString &folder);
    explicit Library(QObject *p = nullptr, bool delegated = false);
    bool submitting() const { return handingOff; }
    void setSubmitting(bool value) {
        if (handingOff == value) return;
        handingOff = value;
        emit submittingChanged();
    }
    bool sharedDownloads() const { return delegated; }
    void refreshCatalogFromDisk();
    bool enqueueRecord(const QVariantMap &record);
    QVariantList models() const { return external + items; }
    QVariantMap find(const QString &id) const;
    bool hasPrevious() const { return !previous.value("results").toList().isEmpty(); }
    Q_INVOKABLE void restoreSearch();
    Q_INVOKABLE void search(QString query, QString author = {});
    Q_INVOKABLE void inspect(QString repo);
    Q_INVOKABLE void checkCards(QString owner, bool retry = false);
    Q_INVOKABLE void stopCards();
    bool checkingCards() const { return cards.busy(); }
    bool cardsCoolingDown() const { return cards.coolingDown(); }
    Q_INVOKABLE void check(QString id);
    Q_INVOKABLE void verify(QString id);
    bool enqueueDraftUpdate(const QString &id, const QVariantMap &metadata, const QString &base, const QVariant &proxy, const QVariantMap &choice = {});
    bool enqueueUpdate(const QVariantMap &selected, const QString &base, const QVariant &proxy);
    bool enqueueVerified(const QVariantMap &selected, const QVariant &proxy);
    Q_INVOKABLE void install(int index, bool vision, int projector = 0, bool draft = false, QString route = QString());
    Q_INVOKABLE void update(QString id, QString route = QString());
    Q_INVOKABLE void remove(QString id);
    Q_INVOKABLE qint64 bytesToRemove(QString id) const;
    Transfer transfer;
  signals:
    void submittingChanged();
    void queueRequested(QVariantMap record);
    void message(QString text);
    void changed();
    void draftsChanged();
    void sourcesFound(QString id,QString engine,QVariantMap result);
    void modelChecked(QString id);
    void draftResults(QStringList repos);
    void searchChanged();
    void searchCompleted();
    void cardProgress();
    void variantsChanged();
    void noticeChanged();
    void showVariants();

  private:
    QNetworkAccessManager net;
    QVariantList external, items, hits, options;
    QVariantMap updates, preview, previous;
    QVariantList catalog;
    QString catalogStatus;
    int sourceGeneration=0;
    QNetworkAccessManager catalogNet;
    void resolveDraft(QVariantMap target, QVariantMap package, QString route = QString());
    // Isolated tests feed public-repository fixtures without contacting the hub.
    friend class DownloadTest;
    friend class StudioUi;
    void startDraft(QVariantMap package, QVariantMap target, QString route = QString(), QVariantMap plan = {});
    void checkFiles(QString folder, QVariantMap package, std::function<void(bool)> done);
    QString notice, searchAuthor, searchTerm;
    void cacheResults();
    ModelCards cards;
    Discovery discovery{false, hits, cards};
    bool waiting = false;
    void note(QString s, bool pending = false);
    void get(QString url, std::function<void(QJsonDocument)> done);
    void enqueue(QVariantMap model, QVariantList files);
    void commit(Transfer &task, QVariantMap m, QVariantList files, int retries = 480);
    bool handingOff = false;
    const bool delegated;
    bool restoring = false;
    void saveDownloads();
    void restoreDownloads();
    void refreshVariants();
    void prepare(QVariantMap m, bool visionOnly = false);
    bool acquireWriter(QLockFile &writer);
    bool registered(const QString &relative, QString except = {}) const;
    void fetchDraft(QVariantMap m, QVariantList files);
};

#pragma once
#include "network/Transfer.h"
#include "models/Discovery.h"
#include <QImage>
#include <QTemporaryDir>

class Pictures final : public QObject {
    Q_OBJECT
    friend class ImageQueue;
    Q_PROPERTY(bool shared READ shared CONSTANT)
    Q_PROPERTY(bool submitting READ submitting NOTIFY changed)
    Q_PROPERTY(QObject *feed READ feed CONSTANT)
    Q_PROPERTY(QVariantList engines READ engines NOTIFY catalogChanged)
    Q_PROPERTY(QVariantList profiles MEMBER profiles NOTIFY catalogChanged)
    Q_PROPERTY(QVariantList inventory READ inventory NOTIFY catalogChanged)
    Q_PROPERTY(QVariantList files MEMBER files NOTIFY catalogChanged)
    Q_PROPERTY(bool checkingCards READ checkingCards NOTIFY cardProgress)
    Q_PROPERTY(bool cardsCoolingDown READ cardsCoolingDown NOTIFY cardProgress)
    Q_PROPERTY(bool searching MEMBER searching NOTIFY found)
    Q_PROPERTY(QString queryStatus MEMBER queryStatus NOTIFY found)
    Q_PROPERTY(QString queryTerm MEMBER queryTerm NOTIFY found)
    Q_PROPERTY(QString inspecting MEMBER inspecting NOTIFY found)
    Q_PROPERTY(QVariantMap releases MEMBER releases NOTIFY releasesChanged)
    Q_PROPERTY(QVariantList results MEMBER results NOTIFY found)
    Q_PROPERTY(QVariantList candidates MEMBER candidates NOTIFY found)
    Q_PROPERTY(QVariantList downloads READ downloads NOTIFY transfersChanged)
    Q_PROPERTY(QVariantList gallery READ gallery NOTIFY historyChanged)
    Q_PROPERTY(QVariantList presets MEMBER presets NOTIFY historyChanged)
    Q_PROPERTY(QVariantList jobs MEMBER jobs NOTIFY jobsChanged)
    Q_PROPERTY(qint64 queueTime READ queueTime NOTIFY changed)
    Q_PROPERTY(QVariantMap settings MEMBER settings NOTIFY catalogChanged)
    Q_PROPERTY(QString status MEMBER status NOTIFY changed)
    Q_PROPERTY(QString progress MEMBER progress NOTIFY changed)
    Q_PROPERTY(QString installation MEMBER installation NOTIFY catalogChanged)
    Q_PROPERTY(bool listening READ listening NOTIFY changed)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(bool active READ generating NOTIFY changed)
    Q_PROPERTY(bool busy READ occupied NOTIFY changed)
  public:
    QObject *feed() { return &discovery; }
    explicit Pictures(QObject *host);
    ~Pictures() override;
    void share();
    bool shared() const { return bool(remote); }
    bool submitting() const { return pending; }
    qint64 queueTime() const { return shared() ? remoteClock : queueClock.elapsed(); }
    bool generating() const { return shared() ? remoteActive : !current.isEmpty(); }
    bool loaded() const { return shared() ? remoteLoaded : worker.state() != QProcess::NotRunning; }
    bool listening() const { return shared() ? remoteListening : api.isListening(); }
    bool occupied() const {
        return pending || !jobs.isEmpty() || loaded() || listening() || !transfers.isEmpty() || !installation.isEmpty();
    }
    QVariantList inventory() const;
    QVariantList gallery() const;
    QVariantList engines() const;
    QVariantMap profile(QString id) const;
    QVariantMap selectedProfile() const { return profile(settings.value("selected").toString()); }
    QString validate(QVariantMap model) const;
    QVariantList downloads() const;
    static QString componentRole(const QString &relative);
    static QVariantList componentSources(const QString &kind);
    Q_INVOKABLE int prepareDependencies(QVariantMap weight);
    Q_INVOKABLE void cancelDependencies();
    static QVariantMap componentRules(const QString &name);
    Q_INVOKABLE QVariantMap suggest(QString name, QString engine, QString kind = {}) const;
    Q_INVOKABLE bool selectable(QString file, QString role) const;
    Q_INVOKABLE bool usableComponent(QString file, QString role) const;
    Q_INVOKABLE QVariantMap automaticProfile(QString file) const;
    Q_INVOKABLE bool useLocal(QString file);
    Q_INVOKABLE void completeLocal(QString file);
    Q_INVOKABLE QStringList downloadedCandidates() const;
    Q_INVOKABLE void scan();
    Q_INVOKABLE void search(QString term, QString type);
    bool checkingCards() const { return cards.busy(); }
    bool cardsCoolingDown() const { return cards.coolingDown(); }
    Q_INVOKABLE void checkCards(QString owner, bool retry = false);
    Q_INVOKABLE void stopCards();
    Q_INVOKABLE void components(QString kind, bool acceleration);
    Q_INVOKABLE void inspect(QString repo, bool fresh = false);
    Q_INVOKABLE void download(QVariantList entries, QString route = QString());
    Q_INVOKABLE void checkTool(QString engine, QString route = QString());
    Q_INVOKABLE QVariantMap describe(QString file) const;
    Q_INVOKABLE void install(QString engine, QString route = QString());
    Q_INVOKABLE void manage(QString engine, bool remove);
    Q_INVOKABLE bool saveProfile(QVariantMap model);
    Q_INVOKABLE void configure(QVariantMap options);
    Q_INVOKABLE QString local(QUrl url) const;
    Q_INVOKABLE QString estimate(double bytes) const;
    Q_INVOKABLE QString warning(QVariantMap job) const;
    Q_INVOKABLE bool submit(QVariantMap job, int count);
    Q_INVOKABLE void cancel(int row);
    Q_INVOKABLE void promote(int row);
    Q_INVOKABLE void release();
    Q_INVOKABLE void listen(bool start, int port, bool lan, QString key);
    Q_INVOKABLE void optimize(QString prompt);
    Q_INVOKABLE void optimizeManaged(QString prompt, QString generation);
    Q_INVOKABLE void preset(QString name, QVariantMap data);
    Q_INVOKABLE void presetsFile(QUrl file, bool save);
    Q_INVOKABLE void favorite(QString id);
    Q_INVOKABLE void erase(QStringList ids);
    Q_INVOKABLE void exportImages(QStringList ids, QUrl destination, bool clean);
    Q_INVOKABLE void copy(QString id);
    Q_INVOKABLE bool pasteReference();
    Q_INVOKABLE bool supportsPhotos() const;
    Q_INVOKABLE void choosePhoto();
    Q_INVOKABLE QString referenceLabel(QString file) const;
    Q_INVOKABLE QUrl referencePreview(QString file) const;
    Q_INVOKABLE void restore(QUrl file);
    Q_INVOKABLE void interrupt();
  signals:
    void completed(QVariantMap job, QString error);
    void changed();
    void jobsChanged();
    void catalogChanged();
    void historyChanged();
    void transfersChanged();
    void found();
    void cardProgress();
    void searchCompleted();
    void inspected(QString repo);
    void dependenciesReady(int request, QVariantList parts);
    void releasesChanged();
    void message(QString text);
    void optimized(QString prompt);
    void restored(QVariantMap job);
    void referenceImported(QString file);
    void plan(QVariantList entries, QString description);

  private:
    using Map = QVariantMap;
    using List = QVariantList;
    std::function<bool(Map)> remote;
    bool pending=false, observing=false, remoteActive=false, remoteListening=false, remoteLoaded=false;
    qint64 remoteClock=0;
    int remoteRevision=0;
    QString lastImage, lastFailure;
    void polish(QString prompt, QNetworkRequest request, QString model);
    QStringList submittedIds;
    void applyRemote(Map report);
    List profiles, files, results, candidates, records, presets, jobs;
    Map settings, current, residency, releases;
    QString queryStatus, queryTerm, inspecting;
    bool searching = false;
    int queryRevision = 0;
    int dependencyRevision = 0;
    List dependencyFiles, checkedParts;
    QString dependencyWeight;
    bool storeProfile(Map model, bool select);
    void configureDownloaded(const List &entries, const QString &primary, const List &parts);
    QSet<QString> invalidComponents;
    void resolveDependencies(int revision, List parts, bool editor);
    static List versionFiles(const QJsonObject &obj);
    ModelCards cards;
    Discovery discovery{true, results, cards};
    QString installation, status = "就绪", progress, token, secret;
    QNetworkAccessManager net, loopback;
    QList<Transfer *> transfers;
    QProcess worker, installer;
    QTimer idle, timeout, sample;
    QElapsedTimer queueClock, elapsed;
    QTemporaryDir references;
    void importReference(const QImage &image);
    QTcpServer api;
    QHash<QString, QPointer<QTcpSocket>> clients;
    QByteArray output, errors;
    int port = 0, revision = 0;
    double wh = 0;
    qint64 sampled = 0;
    QString resolve(QString file) const;
    static QString id();
    static QByteArray json(const QVariant &data);
    void next();
    void run();
    void request(int attempts);
    void done(QImage image, QString error = {});
    void resetWorker();
    void readOutput();
    void accept();
    void respond(QTcpSocket *socket, int code, const Map &body);
    void receive(QTcpSocket *socket, QByteArray request);

    void fetch(List entries, QString name, std::function<QString(List)> publish, bool tool = false, QString route = QString());
    void unpack(QString engine, QString file, QString version);
    void commitInstall(QString engine, QString folder, QString version);
    void installError(QString error);
    void step(QString exe, QStringList args, std::function<void()> success);
    QString executable(QString engine) const;
    bool blocked() const;
};

#pragma once
#include "models/Library.h"
#include "images/Pictures.h"
#include "Registry.h"
#include "network/DownloadRoute.h"
#include "DaemonSession.h"
#include "core/Workspace.h"
#ifdef Q_OS_WIN
#include "LocalInference.h"
#else
#include "ChatSession.h"
#endif

class Studio : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap viewSettings MEMBER viewSettings NOTIFY viewSettingsChanged)
    Q_PROPERTY(QVariantMap settings MEMBER prefs NOTIFY changed)
    Q_PROPERTY(QVariantMap current MEMBER current NOTIFY changed)
    Q_PROPERTY(QVariantMap profile MEMBER config NOTIFY changed)
    Q_PROPERTY(QString state MEMBER state NOTIFY stateChanged)
    Q_PROPERTY(QString detail MEMBER detail NOTIFY stateChanged)
    Q_PROPERTY(QString uptime MEMBER uptime NOTIFY stateChanged)
    Q_PROPERTY(QString log MEMBER log NOTIFY logChanged)
    Q_PROPERTY(QVariantMap cacheFiles MEMBER cacheFiles NOTIFY cacheChanged)
    Q_PROPERTY(QVariantMap resources MEMBER resources NOTIFY resourcesChanged)
    Q_PROPERTY(QVariantMap metrics MEMBER metrics NOTIFY sample)
    Q_PROPERTY(QVariantMap energy MEMBER energy NOTIFY energyChanged)
    Q_PROPERTY(QVariantList usage READ usage NOTIFY usageChanged)
    Q_PROPERTY(QString usageError MEMBER usageError NOTIFY usageChanged)
    Q_PROPERTY(QString chip READ chip CONSTANT)
    Q_PROPERTY(QString memory READ memory CONSTANT)
    Q_PROPERTY(QString base READ base CONSTANT)
    Q_PROPERTY(bool homeOverridden READ homeOverridden CONSTANT)
    Q_PROPERTY(QString homeSource READ homeSource CONSTANT)
    Q_PROPERTY(QString nextHome READ nextHome NOTIFY homeChanged)
    Q_PROPERTY(QUrl homeUrl READ homeUrl CONSTANT)
    Q_PROPERTY(bool changing MEMBER changing NOTIFY stateChanged)
    Q_PROPERTY(QObject *chat READ chat CONSTANT)
    Q_PROPERTY(QObject *services READ services CONSTANT)
    Q_PROPERTY(QString apiAddress READ apiAddress NOTIFY changed)
    Q_PROPERTY(QString visionStatus READ visionStatus NOTIFY stateChanged)
    Q_PROPERTY(bool canPower READ canPower NOTIFY stateChanged)
    Q_PROPERTY(bool canRestart READ canRestart NOTIFY stateChanged)
    Q_PROPERTY(bool canEditProfile READ canEditProfile NOTIFY stateChanged)
  public:
    Q_PROPERTY(QObject *pictures READ pictures CONSTANT)
    Pictures images{this};
    QObject *pictures() { return &images; }
    explicit Studio(Library *lib);
    QString base() const { return Data::home(); }
    QUrl homeUrl() const { return QUrl::fromLocalFile(base()); }
    QString homeSource() const { return Data::homeSource(); }
    bool homeOverridden() const { return Data::homeOverridden(); }
    QString nextHome() const;
    Q_INVOKABLE QString folderPath(QUrl folder) const;
    Q_PROPERTY(bool movingHome READ movingHome NOTIFY homeChanged)
    bool movingHome() const { return bool(moveJob); }
    Q_INVOKABLE void chooseHome(QUrl folder, bool migrate);
    Q_INVOKABLE void cancelMove();
    Q_INVOKABLE void finishMove(bool trash);
    bool cleanEmptyHome = false;
    QVariantList usage() const;
    Q_INVOKABLE QVariantMap usageReport(int period, int offset) const;
    QString chip() const;
    QString memory() const;
    QObject *chat();
    Q_INVOKABLE void focusLog(QString generation);
    QObject *services() { return &background; }
    Q_PROPERTY(QObject *documents READ documents CONSTANT)
    QObject *documents();
    QString apiAddress() const;
    QString visionStatus() const;
    bool canPower() const;
    bool canRestart() const;
    bool canEditProfile() const;
    Q_INVOKABLE void launch(QVariantMap draft);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void choose(QString id);
    Q_INVOKABLE QVariantMap matchVersions(bool picture, const QVariantList &entries) const;
    Q_INVOKABLE QVariantMap matchCatalog(bool picture, const QVariantList &repos);
    Q_INVOKABLE QVariantMap matchTool(bool picture, const QVariantList &tools) const;
    Q_INVOKABLE QVariantMap requiredTool(const QVariantMap &model) const;
    Q_INVOKABLE bool chooseWithTool(QString id, QString tool);
    Q_PROPERTY(QVariantMap profiles READ profiles NOTIFY changed)
    QVariantMap profiles() const;
    Q_INVOKABLE void chooseTool(QString tool);
    Q_PROPERTY(QVariantMap capabilities READ capabilities NOTIFY changed)
    QVariantMap capabilities() const;
    Q_INVOKABLE bool save(QVariantMap draft);
    QString language() const { return prefs.value("language").toString(); }
    Q_INVOKABLE bool setLanguage(const QString &mode);
    Q_INVOKABLE void setModelDownloadProxy(bool enabled);
    Q_INVOKABLE void preferences(QString cache, bool reduced);
    Q_INVOKABLE bool setTariff(bool enabled, double flat, double peak, double valley, int start, int end);
    Q_INVOKABLE void setViewOption(const QString &name, QVariant value);
    Q_INVOKABLE void inspectCache();
    Q_INVOKABLE void clearCache(QString token);
    Q_INVOKABLE bool validProxy(QString s) const { return !s.trimmed().isEmpty() && !DownloadRoute::resolve(s,true).isEmpty(); }
    Q_INVOKABLE void copy(QString s);
    Q_INVOKABLE void reveal(QString name);
    Q_INVOKABLE QStringList lines(QString query, QString filter) const;
    Q_INVOKABLE QVariantList history(bool prefill, int minutes) const;
  signals:
    void changed();
    void homeChanged();
    void moveProgress(int percent);
    void moveResult(QString error, bool final);
    void stateChanged();
    void cacheChanged();
    void sample();
    void resourcesChanged();
    void usageChanged();
    void energyChanged();
    void viewSettingsChanged();
    void logChanged();
    void message(QString text);
    void launchFailed(QString reason);

  private:
    DaemonSession background;
    std::unique_ptr<QLockFile> migrationLock, catalogLock;
    std::shared_ptr<Data::WorkspaceMove> moveJob;
    QFutureWatcher<QString> moveWatcher;
    void refresh();
    void poll();
    QString logGeneration, lastLogPath;
    void readLog();
    void cacheCommand(QString token);
    QVariantMap cacheFiles;
    void refreshUsage();
    void refreshEnergy(const QVariantMap &record);
    QVariantMap energy;
    QMap<QString, QVariantMap> energyIndex;
    QDateTime previousMachine;
    QMap<QString,QVariantMap> machineIndex;
    QVariantList legacyDays;
    qint64 machineRevision = 0;
    bool legacyRead = false;
    QString energyEngine, usageEngine;
    qint64 energyRevision = 0, usageRevision = -1;
    bool loadUsage();
#ifndef Q_OS_WIN
    void splashControl(QProcess *job, const QString &action);
#endif
    qint64 lastMeterStart = 0;
    QString lastMeterSession;
    QVariantMap hours;
    QDate usageDate;
    QString usageSignature, usageError;
    bool collecting = false;
    qint64 retryAt = 0;
    void report(QString next, QString reason);
    void execute(QString action, std::function<void()> after = {});
#ifdef Q_OS_WIN
    LocalInference inference;
    QString nextModel;
    bool restart = false, reconfigure = false;
    bool saveProfile(QVariantMap draft, bool launching);
    void syncLocal();
    void collectLocalMetrics();
    void selectLocal(const QString &id);
    int profileIndex(const QString &tool) const;
#else
    ChatSession session;
    void syncChat();
#endif
    void readCounters();
    void applyCounters(QVariantMap counters);
    void llamaMetrics(const QByteArray &body);
    QString metricGeneration;
    void pollSharedMetrics();
    QVariantMap sharedInstance() const;
    void updateMetrics(QVariantMap data);
    const ToolSpec *engine = nullptr;
    Library *library;
    QVariantMap resources;
    QVariantMap prefs, current, config, metrics, viewSettings;
    QString state = "off", detail, uptime = "00:00:00", log;
    bool changing = false;
    QNetworkAccessManager local;
    QPointer<QNetworkReply> probe;
    QTimer timer;
    int pid = 0;
    qint64 started = 0, lastLogSize = -1;
    QList<QPair<double, double>> points;
    QVariantMap previous;
};

#include "Studio.h"
#include "core/Language.h"
#include "LaunchProfile.h"
#include "core/History.h"
#include <QtConcurrent>
#include <QGuiApplication>
#include <QClipboard>
#include <QDesktopServices>
using namespace Data;
QVariantMap Studio::capabilities() const {
#ifdef Q_OS_WIN
    return {{"platform","windows"},{"unifiedMemory",false},{"diskCache",false}};
#else
    return {{"platform","macos"},{"unifiedMemory",true},{"diskCache",engine && engine->id == "splash"}};
#endif
}
#ifndef Q_OS_WIN
static QString llamaFile(const Map &model) {
    return "config/profiles/llama/" + idOf(model) + ".json";
}
Map Studio::profiles() const {
    auto splash = profile(current);
    if (!splash.contains("draftEnabled")) splash["draftEnabled"] = true;
    bool vision = false;
    for (auto file : current.value("files").toList())
        vision |= file.toMap().value("role") == "vision";
    Map llama{{"engine","llama"},{"port",9931},{"modelId",current.value("alias",idOf(current))},
              {"maxContext","128K"},{"gpuLayers","auto"},{"kvType","f16"},{"flash","auto"},
              {"threads","auto"},{"batch","512"},{"vision",vision},{"replyLimit","4096"},{"temperature","auto"}};
    if (isXiaomiOcr(current)) {
        llama["maxContext"] = "8K";
        llama["temperature"] = "0";
    }
    if (!current.isEmpty() && safe(idOf(current)) && !idOf(current).contains('/'))
        llama.insert(read(llamaFile(current)));
    llama["localWorker"] = true;
    llama["mutablePort"] = true;
    llama["engine"] = "llama";
    return {{"llama", llama}, {"splash", splash}};
}
void Studio::chooseTool(QString id) {
    if (!Registry::find(id) || changing || state != "off" || session.generating()) {
        emit message("请先停止当前服务");
        return;
    }
    Guard guard;
    auto next = settings();
    next["defaultEngine"] = id;
    if (!guard.locked || QFileInfo::exists(path("run/splash.pid")) || QFileInfo::exists(path("run/llama.pid"))
        || !write("config/settings.json", next)) {
        emit message("请检查运行记录或配置目录权限");
        return;
    }
    usageDate = {};
    usageSignature.clear();
    usageError.clear();
    lastLogSize = -1;
    log.clear();
    emit logChanged();
    refresh();
    poll();
}
void Studio::syncChat() {
    const auto model = config.value("modelId",current.value("alias")).toString();
    QNetworkRequest req{QUrl(apiAddress() + "/chat/completions")};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    if (engine && engine->id == "splash" && qEnvironmentVariableIsSet("SPLASH_API_KEY"))
        req.setRawHeader("Authorization","Bearer " + qgetenv("SPLASH_API_KEY"));
    if (session.property("activeId").toString() != idOf(current) || session.chatModel != model || session.chatRequest.url() != req.url() ||
        session.chatParameters.value("engine") != config.value("engine") ||
        session.chatParameters.value("vision") != config.value("vision")) {
        session.setProperty("activeId",idOf(current));
        session.cancel();
        session.newChat();
        session.visionRejected = session.visionVerified = false;
    }
    session.setArchive(engine ? engine->id : QString(),idOf(current).isEmpty() ? QString() : idOf(current) + "/" + model);
    session.chatRequest = req;
    session.chatModel = model;
    session.chatParameters = config;
    session.chatParameters["ocr"] = isXiaomiOcr(current);
    if (!config.contains("temperature")) session.chatParameters["temperature"] = "auto";
    if (!config.contains("replyLimit")) session.chatParameters["replyLimit"] = "4096";
    session.ready = state == "running" && !changing && !model.isEmpty();
    session.images = session.ready && config.value("vision").toBool() && !session.visionRejected;
    session.detail = detail;
    session.capability = model + " · " + config.value("maxContext").toString();
    emit session.changed();
}
Studio::Studio(Library *lib) : library(lib) {
    local.setProxy(QNetworkProxy::NoProxy);
    session.network.setProxy(QNetworkProxy::NoProxy);
    connect(&session,&ChatSession::responseChanged,this,&Studio::stateChanged,Qt::QueuedConnection);
    connect(this,&Studio::changed,this,&Studio::syncChat);
    connect(this,&Studio::stateChanged,this,&Studio::syncChat);
    viewSettings = read("config/interface.json");
    connect(lib, &Library::changed, this, &Studio::refresh);
    connect(lib, &Library::message, this, &Studio::message);
    refresh();
    connect(&timer, &QTimer::timeout, this, &Studio::poll);
    poll();
    timer.start(1500);
}
void Studio::refresh() {
    prefs = settings();
    current = library->find(prefs["active"].toString());
    engine = Registry::find(prefs.value("defaultEngine").toString());
    if (!engine) engine = &Registry::defaultTool();
    config = profiles().value(engine->id).toMap();
    emit changed();
}
QObject *Studio::chat() { return &session; }
QString Studio::apiAddress() const { return "http://127.0.0.1:" + config.value("port").toString() + "/v1"; }
QString Studio::visionStatus() const { return config.value("vision").toBool() ? "视觉已启用" : "纯文本"; }
bool Studio::canPower() const { return !changing; }
bool Studio::canRestart() const { return !changing && state == "running"; }
bool Studio::canEditProfile() const { return !changing && !session.generating(); }
#endif
bool Studio::setLanguage(const QString &mode) {
    if (!Language::modes.contains(mode)) return false;
    {
        Guard guard;
        if (!guard.locked) {
            emit message("工作目录正忙，请稍后重试");
            return false;
        }
        const QString file = "config/settings.json";
        QFile input(path(file));
        QJsonObject settings;
        if (input.exists()) {
            if (!input.open(QIODevice::ReadOnly)) {
                emit message("无法读取配置");
                return false;
            }
            const auto document = QJsonDocument::fromJson(input.readAll());
            input.close();
            if (!document.isObject()) {
                emit message("配置格式错误，请检查 settings.json");
                return false;
            }
            settings = document.object();
        }
        settings["language"] = mode;
        if (!write(file, settings.toVariantMap())) {
            emit message("无法保存语言设置");
            return false;
        }
        prefs["language"] = mode;
    }
    emit changed();
    return true;
}
QVariantMap Studio::requiredTool(const QVariantMap &model) const {
    if (!isXiaomiOcr(model))
        return {};
    const auto *spec = Registry::find("llama");
    if (!spec)
        return {};
#ifdef Q_OS_WIN
    bool available = false;
    for (const auto &candidate : inference.backends) {
        if (candidate.tool == spec->id && idOf(candidate.entry) == idOf(model)) {
            available = !candidate.localWorker() || QFileInfo(candidate.workerPath()).isFile();
            break;
        }
    }
#else
    const QFileInfo server(path(spec->directory() + "/llama-server"));
    const bool available = server.isFile() && server.isExecutable();
#endif
    return {{"id", spec->id}, {"name", spec->display}, {"available", available}};
}

bool Studio::chooseWithTool(QString id, QString tool) {
    const auto required = requiredTool(library->find(id));
    if (id.isEmpty() || tool.isEmpty() || required.value("id") != tool ||
        !required.value("available").toBool() || library->transfer.contains(id)) {
        emit message("模型或推理工具已不可用，请检查后重试");
        return false;
    }
#ifdef Q_OS_WIN
    const bool busy = !inference.canSelect();
#else
    const bool busy = session.generating();
#endif
    if (changing || state != "off" || busy || documents()->property("busy").toBool()) {
        emit message("请等待服务停止并结束当前任务后再切换");
        return false;
    }
    {
        Guard guard;
        if (!guard.locked) {
            emit message("配置正在使用，请稍后重试");
            return false;
        }
        auto next = settings();
#ifdef Q_OS_WIN
        next["activeTool"] = tool;
#else
        if (QFileInfo::exists(path("run/splash.pid")) || QFileInfo::exists(path("run/llama.pid"))) {
            emit message("检测到服务运行记录，请检查服务状态");
            return false;
        }
        next["defaultEngine"] = tool;
#endif
        next["active"] = id;
        if (!write("config/settings.json", next)) {
            emit message("无法保存模型和推理工具");
            return false;
        }
        prefs = next;
    }
    lastLogSize = -1;
    log.clear();
    emit logChanged();
    points.clear();
    metrics.clear();
    emit sample();
#ifdef Q_OS_WIN
    selectLocal(id);
#else
    usageDate = {};
    usageSignature.clear();
    usageError.clear();
#endif
    refresh();
#ifndef Q_OS_WIN
    poll();
#endif
    emit message("已切换模型和推理工具");
    return true;
}

void Studio::copy(QString s) {
    QGuiApplication::clipboard()->setText(s);
    emit message("已复制");
}
void Studio::reveal(QString name) {
    auto dir = name == "imageEngines" ? path("engines/images")
               : name == "cache"              ? prefs.value("cache").toString()
               : name == "logs" && engine  ? QFileInfo(path(engine->log())).absolutePath()
               : name == "logs"             ? path("run/logs")
               : name == "engine" && engine ? config.value("directory", path(engine->directory())).toString()
                                            : prefs["models"].toString();
    if ((name == "engine" || name == "imageEngines") && !QDir(dir).exists() && QDir(path("engines")).exists())
        dir = path("engines");
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(dir)))
        emit message("无法打开目录");
}
QString Studio::nextHome() const {
    const auto saved = Data::savedHome();
    return homeOverridden() || saved.isEmpty() ? base() : saved;
}

QString Studio::folderPath(QUrl folder) const {
    return folder.isEmpty() ? Data::defaultHome() : folder.toLocalFile();
}

void Studio::chooseHome(QUrl folder, bool migrate) {
    if (moveJob) return;
    if (migrate && (documents()->property("busy").toBool() || documents()->property("dirty").toBool())) {
        emit moveResult("迁移后应用将退出，请先完成文档识别并导出或清除临时结果",false);
        return;
    }
    if (library->submitting() || images.occupied() || homeOverridden() || state != "off" || changing || library->transfer.busy() || library->property("busy").toBool()) {
        emit moveResult("请先停止服务并完成当前任务",false);
        return;
    }
    const auto target = folderPath(folder);
    if (!migrate || QFileInfo(target)==QFileInfo(base())) {
        if (!Data::saveHome(target)) {
            emit moveResult("无法保存工作目录，请选择可写的本地文件夹",false);
            return;
        }
        emit homeChanged();
        emit message(nextHome() == base() ? "已保留当前工作目录" : "工作目录将在下次启动时生效");
        return;
    }
    if (!QDir::isAbsolutePath(target) || (folder.isEmpty() && !QDir().mkpath(target))) {
        emit moveResult("无法打开目标目录",false);
        return;
    }
    migrationLock = std::make_unique<QLockFile>(path("run/llmsd.lock"));
    migrationLock->setStaleLockTime(0);
    if (!migrationLock->tryLock()) {
        migrationLock.reset();
        emit moveResult("请先停止后台实例、网关和 modelisled，再迁移工作目录",false);
        return;
    }
    if (library->sharedDownloads()) {
        catalogLock = std::make_unique<QLockFile>(path("run/studio.lock"));
        catalogLock->setStaleLockTime(0);
        if (!catalogLock->tryLock()) {
            catalogLock.reset();
            migrationLock.reset();
            emit moveResult("工作目录正忙，请稍后重试",false);
            return;
        }
    }
    timer.stop();
    History::closeForMove();
    moveJob = std::make_shared<Data::WorkspaceMove>(target);
    emit homeChanged();
    connect(&moveWatcher,&QFutureWatcher<QString>::progressValueChanged,this,&Studio::moveProgress,Qt::UniqueConnection);
    connect(&moveWatcher,&QFutureWatcher<QString>::finished,this,[this] {
        QString error;
        if (!moveJob->completed) {
            error = moveWatcher.isCanceled() ? "已取消迁移" : moveWatcher.result();
            moveJob.reset();
            catalogLock.reset();
            migrationLock.reset();
            timer.start();
        }
        emit homeChanged();
        emit moveResult(error,false);
    },Qt::SingleShotConnection);
    moveWatcher.setFuture(QtConcurrent::run([job=moveJob](QPromise<QString> &promise) {
        promise.addResult(job->copy(promise));
    }));
}

void Studio::cancelMove() {
    if (moveJob && moveWatcher.isRunning()) moveWatcher.cancel();
}

void Studio::finishMove(bool trash) {
    if (!moveJob || moveWatcher.isRunning() || !moveJob->completed) return;
    if (!trash) {
        QCoreApplication::quit();
        return;
    }
    connect(&moveWatcher,&QFutureWatcher<QString>::finished,this,[this] {
        const auto error = moveWatcher.result();
        if (error.isEmpty()) {
            cleanEmptyHome = true;
            moveJob.reset();
            QCoreApplication::quit();
        } else emit moveResult(error,true);
    },Qt::SingleShotConnection);
    moveWatcher.setFuture(QtConcurrent::run([job=moveJob] { return job->trashOriginals(); }));
}

void Studio::setModelDownloadProxy(bool enabled) {
    if (modelProxy(prefs) == enabled) return;
    {
        Guard guard;
        if (!guard.locked || movingHome()) {
            emit message("正在更新设置，请稍后重试");
            return;
        }
        auto next = settings();
        next["modelDownloadProxy"] = enabled;
        if (!write("config/settings.json", next)) {
            emit message("无法保存下载代理设置");
            return;
        }
        prefs = next;
    }
    emit changed();
    const auto tasks = library->transfer.tasks() + images.downloads();
    for (const auto &item : tasks)
        item.value<Transfer *>()->reconnectModel();
}

void Studio::preferences(QString cache, bool reduced) {
    Guard guard;
    cache = QDir::cleanPath(cache);
    const bool changedCache = cache != prefs["cache"].toString();
    if (!guard.locked || changing || (changedCache && library->transfer.busy())) {
        emit message("请先完成当前任务");
        return;
    }
    if (changedCache && state != "off") {
        emit message("更改路径前请先停止服务");
        return;
    }
    if (!QDir::isAbsolutePath(cache)) {
        emit message("请使用绝对路径");
        return;
    }
    auto next = settings();
    next["cache"] = cache;
    next.remove("proxy");
    next.remove("useProxy");
    next["reduceMotion"] = reduced;
    if (!write("config/settings.json", next)) {
        emit message("无法写入偏好设置");
        return;
    }
    refresh();
    emit message("已保存偏好设置");
}
#ifndef Q_OS_WIN
bool Studio::save(Map draft) {
    Guard guard;
    if (!guard.locked || changing || current.isEmpty() || !safe(idOf(current)) || idOf(current).contains('/') || library->transfer.contains(idOf(current))) {
        emit message("服务正在切换或模型正在更新");
        return false;
    }
    const auto target = draft.value("engine").toString();
    const bool llama = target == "llama";
    if (isXiaomiOcr(current) && (!llama || !draft.value("vision").toBool())) {
        emit message("小米 OCR 需要选择 llama.cpp 并开启图片输入");
        return false;
    }
    const int ctx = draft.value("maxContext").toString().chopped(1).toInt();
    const int port = draft.value("port").toInt();
    if (!Registry::find(target) || !canEditProfile() ||
        (llama ? (ctx < 2 || ctx > 512 || port < 1024 || port > 65535 ||
                  draft.value("modelId").toString().trimmed().isEmpty() ||
                  (draft.value("flash") == "off" && draft.value("kvType") != "f16")) : !validProfile(draft))) {
        emit message("参数无效，请核对模型、KV 精度、上下文与端口");
        return false;
    }
    if (llama && !QDir().mkpath(path("config/profiles/llama"))) return false;
    if (!write(llama ? llamaFile(current) : "config/profiles/" + idOf(current) + ".json", draft)) {
        emit message("无法保存启动配置");
        return false;
    }
    if (engine && engine->id == target) config = draft;
    emit changed();
    return true;
}
void Studio::launch(Map draft) {
    const auto folder = current.value("draft").toString();
    if (engine && engine->id == "splash" && !folder.isEmpty() && draft.value("draftEnabled",true).toBool() &&
        !Library::draftReady(folder)) {
        emit message("DFlash2 组件不完整，请修复组件或关闭推测解码");
        return;
    }
    if (!engine || draft.value("engine") != engine->id || !save(draft))
        return;
    if (state == "off" && engine->background && background.available())
        background.serve(idOf(current),engine->id,LaunchProfile::context(draft));
    else if (state == "off")
        execute("launch");
    else
        execute("stop", [this] { execute("launch"); });
}
void Studio::stop() {
    if (!changing && state != "off")
        execute("stop");
}
void Studio::choose(QString id) {
    if (changing || library->transfer.contains(id) || library->find(id).isEmpty() || idOf(current) == id)
        return;
    if (isXiaomiOcr(library->find(id)) && (state != "off" || !engine || engine->id != "llama")) {
        emit message(state != "off" ? "请等服务停止后再切换模型"
                                  : "此模型需要 llama.cpp，请先在「推理工具」中选择 llama.cpp");
        return;
    }
    bool restart = state != "off";
    if (restart && engine && engine->id == "splash") {
        const auto target = library->find(id);
        const auto folder = target.value("draft").toString();
        if (!folder.isEmpty() && profile(target).value("draftEnabled",true).toBool() && !Library::draftReady(folder)) {
            emit message("目标模型的 DFlash2 组件不完整，已取消切换");
            return;
        }
    }
    auto select = [this, id, restart] {
        {
            Guard g;
            auto next = settings();
            next["active"] = id;
            if (!g.locked || QFileInfo::exists(path(engine->record())) ||
                library->find(id).isEmpty() || !write("config/settings.json", next)) {
                emit message("无法切换模型，请检查服务状态");
                return;
            }
        }
        refresh();
        if (restart)
            launch(config);
        else
            emit message("已切换模型");
    };
    if (restart)
        execute("stop", select);
    else
        select();
}
void Studio::execute(QString action, std::function<void()> after) {
    if (!engine) {
        emit message("未找到推理工具");
        return;
    }
    session.cancel();
    changing = true;
    if (probe) {
        probe->disconnect(this);
        probe->abort();
        probe->deleteLater();
        probe.clear();
    }
    report(action == "stop" ? "stopping" : "starting",
           action == "stop" ? "正在停止服务" : "正在启动 " + engine->display);
    auto *p = new QProcess(this);
    p->setWorkingDirectory(path(engine->directory()));
    p->setProcessChannelMode(QProcess::MergedChannels);
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        changing = false;
        emit message("无法执行控制脚本：" + p->errorString());
        p->deleteLater();
        poll();
    });
    connect(p, &QProcess::finished, this, [this, p, after, action](int exit, QProcess::ExitStatus status) {
        auto output = QString::fromUtf8(p->readAll()).trimmed();
        p->deleteLater();
        changing = false;
        if (exit || status != QProcess::NormalExit) {
            emit message(output.isEmpty() ? "控制脚本异常退出" : output.right(320));
            poll();
            return;
        }
        if (action == "stop") {
            pid = 0;
            report("off", "已停止");
        }
        poll();
        if (after)
            after();
    });
    if (engine->id == "llama") {
        QFile script(":/scripts/mac-llama.py");
        script.open(QIODevice::ReadOnly);
        p->setWorkingDirectory(home());
        p->start(QFileInfo(path(Registry::defaultTool().python)).isExecutable() ?
                     path(Registry::defaultTool().python) : "/usr/bin/python3",
                 {"-I","-B","-c",QString::fromUtf8(script.readAll()),action});
        return;
    }
    splashControl(p,action);
}

// Use the matching collector before log rotation, even for older installations.
// Resolve launcher imports against the installed engine without replacing its files.
void Studio::splashControl(QProcess *job, const QString &action) {
    QFile script(":/scripts/splash-control.py");
    script.open(QIODevice::ReadOnly);
    job->setWorkingDirectory(path(engine->directory()));
    job->start(path(engine->python), {"-I","-B","-c",
        "import sys,os; __file__=os.path.abspath('splash-control.py'); sys.path.insert(0,os.getcwd())\n"
        + QString::fromUtf8(script.readAll()),action,QCoreApplication::applicationDirPath()+"/llm-energy"});
}
#endif

bool Studio::setTariff(bool enabled, double flat, double peak, double valley, int start, int end) {
    auto rates = viewSettings.value("timeTariff").toMap();
    if (enabled) {
        if (!qIsFinite(peak) || !qIsFinite(valley) || peak < 0 || valley < 0 || peak > 10000 ||
            valley > 10000 || start < 0 || start >= 96 || end < 0 || end >= 96 || start == end)
            return false;
        rates = {{"peak", peak}, {"valley", valley}, {"start", start}, {"end", end}};
    }
    rates["enabled"] = enabled;
    auto next = viewSettings;
    if (!enabled) {
        if (!qIsFinite(flat) || flat < 0 || flat > 10000)
            return false;
        next["pricePerKWh"] = flat;
    }
    next["timeTariff"] = rates;
    if (!write("config/interface.json", next)) {
        emit message("无法保存电价设置");
        return false;
    }
    viewSettings = next;
    emit viewSettingsChanged();
    emit message(enabled ? "已启用峰谷电价" : "统一电价已保存");
    return true;
}

void Studio::setViewOption(const QString &name, QVariant value) {
    if (name == "pricePerKWh") {
        bool ok = false;
        double price = value.toDouble(&ok);
        if (!ok || !qIsFinite(price) || price < 0 || price > 10000) {
            emit message("请输入有效电价");
            return;
        }
        value = price;
    } else if (name == "appearance") {
        if (value != "system" && value != "light" && value != "dark")
            return;
    } else if (name == "chartMinutes") {
        const auto minutes = value.toInt();
        if (minutes != 1 && minutes != 5 && minutes != 60)
            return;
        value = minutes;
    } else if (name == "energyCostChart" || name == "chartPrefill" || name == "logWarningsOnly" || name == "followLogs") {
        value = value.toBool();
    } else
        return;
    if (viewSettings.value(name) == value)
        return;
    auto next = viewSettings;
    next[name] = value;
    if (!write("config/interface.json", next)) {
        emit message("无法保存界面设置");
        return;
    }
    viewSettings = next;
    emit viewSettingsChanged();
    if (name == "pricePerKWh")
        emit message("电价已保存");
}

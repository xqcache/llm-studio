#include "Studio.h"
#include <QGuiApplication>
#include <QClipboard>
#include <QDesktopServices>
using namespace Data;
#ifndef Q_OS_WIN
Studio::Studio(Library *lib) : library(lib) {
    local.setProxy(QNetworkProxy::NoProxy);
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
    config = profile(current);
    engine = Registry::find(config.value("engine", prefs.value("defaultEngine")).toString());
    emit changed();
}
QObject *Studio::chat() { return nullptr; }
QString Studio::apiAddress() const { return "http://127.0.0.1:" + config.value("port").toString() + "/v1"; }
QString Studio::visionStatus() const { return config.value("vision").toBool() ? "视觉已启用" : "纯文本"; }
bool Studio::canPower() const { return !changing; }
bool Studio::canRestart() const { return !changing && state == "running"; }
bool Studio::canEditProfile() const { return true; }
#endif
void Studio::copy(QString s) {
    QGuiApplication::clipboard()->setText(s);
    emit message("已复制");
}
void Studio::reveal(QString name) {
    auto dir = name == "cache"              ? prefs.value("cache").toString()
               : name == "logs" && engine  ? QFileInfo(path(engine->log())).absolutePath()
               : name == "logs"             ? path("run/logs")
               : name == "engine" && engine ? config.value("directory", path(engine->id)).toString()
                                            : prefs["models"].toString();
    if (name == "engine" && !QDir(dir).exists() && QDir(path("engines")).exists())
        dir = path("engines");
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(dir)))
        emit message("无法打开目录");
}
void Studio::preferences(QString models, QString cache, bool reduced) {
    Guard guard;
    if (!guard.locked || changing ||
        ((models != prefs["models"].toString() || cache != prefs["cache"].toString()) &&
         library->transfer.busy())) {
        emit message("请先完成当前任务");
        return;
    }
    models = QDir::cleanPath(models);
    cache = QDir::cleanPath(cache);
    if ((models != prefs["models"].toString() || cache != prefs["cache"].toString()) && state != "off") {
        emit message("更改路径前请先停止服务");
        return;
    }
    if (!QDir::isAbsolutePath(models) || !QDir::isAbsolutePath(cache) || !QFileInfo(models).isDir()) {
        emit message("请使用绝对路径和现有的模型目录");
        return;
    }
    if (models != prefs["models"].toString()) {
        for (auto m : library->models()) {
            if (m.toMap().value("managedExternally").toBool())
                continue;
            for (auto f : m.toMap()["files"].toList()) {
                auto rel = f.toMap()["path"].toString();
                if (!under(models, rel) ||
                    QFileInfo(models + "/" + rel).size() != f.toMap()["size"].toLongLong()) {
                    emit message("新目录缺少已登记文件，请先迁移模型");
                    return;
                }
            }
        }
    }
    auto next = prefs;
    next["models"] = models;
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
    if (!guard.locked || changing || current.isEmpty() || library->transfer.modelId() == idOf(current)) {
        emit message("服务正在切换或模型正在更新");
        return false;
    }
    if (!engine || draft.value("engine").toString() != engine->id) {
        emit message("当前推理工具未接入");
        return false;
    }
    if (!validProfile(draft)) {
        emit message("参数无效，请核对内存、上下文与端口");
        return false;
    }
    if (!write("config/profiles/" + idOf(current) + ".json", draft)) {
        emit message("无法保存启动配置");
        return false;
    }
    config = draft;
    emit changed();
    return true;
}
void Studio::launch(Map draft) {
    if (!save(draft))
        return;
    if (state == "off")
        execute("launch");
    else
        execute("stop", [this] { execute("launch"); });
}
void Studio::stop() {
    if (!changing && state != "off")
        execute("stop");
}
void Studio::choose(QString id) {
    if (changing || library->transfer.modelId() == id || library->find(id).isEmpty() || idOf(current) == id)
        return;
    bool restart = state != "off";
    auto select = [this, id, restart] {
        {
            Guard g;
            auto next = prefs;
            next["active"] = id;
            if (!g.locked || QFileInfo::exists(path(Registry::defaultTool().record())) ||
                library->find(id).isEmpty() || !write("config/settings.json", next)) {
                emit message("无法切换模型，请检查服务状态");
                return;
            }
        }
        refresh();
        if (restart)
            execute("launch");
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
    p->setWorkingDirectory(path(engine->id));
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
    p->start(path(engine->python), {"-B", "-s", path(engine->controller), action});
}
#endif

QString Studio::proxyInfo() const {
    QStringList addresses;
    const auto &tool = engine ? *engine : Registry::defaultTool();
    for (const auto &origin : {Registry::modelEndpoint, tool.endpoint, tool.release}) {
        if (origin.isEmpty())
            continue;
        auto p = systemProxy(QUrl(origin));
        auto str = p.type() == QNetworkProxy::NoProxy
                       ? QStringLiteral("未检测到代理")
                       : QString(p.type() == QNetworkProxy::Socks5Proxy ? "SOCKS5 " : "HTTP ") +
                             p.hostName() + ":" + QString::number(p.port());
        addresses << QUrl(origin).host() + "  ·  " + str;
    }
    return addresses.join("\n");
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
    } else if (name == "chartMinutes") {
        const auto minutes = value.toInt();
        if (minutes != 1 && minutes != 5 && minutes != 60)
            return;
        value = minutes;
    } else if (name == "chartPrefill" || name == "logWarningsOnly" || name == "followLogs") {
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

void Studio::setProxy(bool tools, bool enabled) {
    auto next = prefs;
    next[tools ? "inferenceToolProxy" : "modelRepositoryProxy"] = enabled;
    if (!write("config/settings.json", next)) {
        emit message("无法保存代理设置");
        emit changed();
        return;
    }
    prefs = next;
    emit changed();
    if (enabled && systemProxy(QUrl(tools ? (engine ? engine->release : Registry::defaultTool().release)
                                          : Registry::modelEndpoint))
                           .type() == QNetworkProxy::NoProxy)
        emit message("未检测到系统代理，请检查系统网络设置或关闭该开关");
}

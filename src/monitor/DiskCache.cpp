#include "engine/Studio.h"
using namespace Data;

void Studio::inspectCache() { cacheCommand({}); }

void Studio::clearCache(QString token) {
    if (!token.isEmpty() && token == cacheFiles.value("token").toString() &&
        cacheFiles.value("path") == prefs.value("cache"))
        cacheCommand(token);
}

void Studio::cacheCommand(QString token) {
    if (!engine || engine->id != "splash" || state != "off" || changing || cacheFiles.value("busy").toBool())
        return;
    const bool clearing = !token.isEmpty();
    if (clearing) {
        changing = true;
        emit stateChanged();
    }
    cacheFiles = {{"busy", true}};
    emit cacheChanged();
    auto *process = new QProcess(this);
    const auto done = [this, process, clearing](bool ok) {
        auto result = QJsonDocument::fromJson(process->readAllStandardOutput()).object().toVariantMap();
        auto error = QString::fromUtf8(process->readAllStandardError()).trimmed();
        process->deleteLater();
        if (!ok || result.isEmpty() || result.value("path") != prefs.value("cache")) {
            cacheFiles = {
                {"error", error.isEmpty() ? QString("无法核实缓存目录，请刷新后重试") : error.right(200)}};
        } else if (clearing) {
            cacheFiles.clear();
            emit message("已清理持久化缓存");
        } else {
            cacheFiles = result;
        }
        if (clearing) {
            changing = false;
            emit stateChanged();
        }
        emit cacheChanged();
        if (clearing && cacheFiles.isEmpty())
            inspectCache();
    };
    connect(process, &QProcess::errorOccurred, this, [done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            done(false);
    });
    connect(process, &QProcess::finished, this, [done](int code, QProcess::ExitStatus status) {
        done(code == 0 && status == QProcess::NormalExit);
    });
    QStringList args{"-B", "-s", path(engine->controller)};
    if (clearing)
        args << "cache-clear" << token;
    else
        args << "cache-info";
    process->start(path(engine->python), args);
}

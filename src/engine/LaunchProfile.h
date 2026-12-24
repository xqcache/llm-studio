#pragma once
#include "core/Data.h"
#include "Registry.h"

namespace LaunchProfile {
using namespace Data;
inline Map saved(const QString &engine, const QString &id) {
    if (id.isEmpty() || !safe(id) || id.contains('/')) return {};
#ifdef Q_OS_WIN
    // LocalBackend stores this one file at the workspace config root.
    QFile file(home()+"/config/windows-inference.json");
    if (!file.open(QIODevice::ReadOnly)) return {};
    const auto all = QJsonDocument::fromJson(file.readAll()).object().toVariantMap();
    auto profile = all.value(engine).toMap();
    if (read("config/models.json").value("models").toList().size()>1) profile.remove("modelId");
    profile.insert(all.value(engine+"-"+id).toMap());
    if (profile.contains("apiBase")) profile["port"] = QUrl(profile["apiBase"].toString()).port();
    return profile;
#else
    return read("config/profiles/"+(engine=="llama" ? QString("llama/") : QString())+id+".json");
#endif
}
inline int context(const Map &profile, int fallback=4096) {
    const auto value = profile.value("maxContext").toString().toUpper();
    if (value.endsWith('K')) {
        const auto size = value.chopped(1).toDouble();
        return size>0 && size<=1024 ? qRound(size*1024) : 0;
    }
    return profile.value("context",fallback).toInt();
}
inline bool installed(const QString &engine) {
    const auto *tool = Registry::find(engine);
    if (!tool || !tool->background) return false;
    if (engine=="splash")
        return QFileInfo(path(tool->python)).isExecutable() && QFileInfo(path(tool->directory()+"/install/launcher.py")).isFile();
    auto executable = path(tool->directory()+"/llama-server");
#ifdef Q_OS_WIN
    executable += ".exe";
#endif
    return QFileInfo(executable).isExecutable() || !QStandardPaths::findExecutable("llama-server").isEmpty();
}
inline void authorize(QNetworkRequest &request, const Map &info) {
    if (info.value("engine")=="splash" && !qgetenv("SPLASH_API_KEY").isEmpty())
        request.setRawHeader("Authorization","Bearer "+qgetenv("SPLASH_API_KEY"));
}
}

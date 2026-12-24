#pragma once
#include <QString>
#include <QList>

// Only compiled-in adapters may specify executables and distribution URLs.
struct ToolSpec {
    QString id, display, endpoint, release, pkg, source, options, python, controller;
    bool background = false;
    QString directory() const {
#ifdef Q_OS_WIN
        return "engines/" + pkg;
#else
        return id == "llama" ? "engines/llama.cpp" : "engines/" + id;
#endif
    }
    QString record() const {
        return python.isEmpty() ? "run/studio-windows/" + id + ".lock" : "run/" + id + ".pid";
    }
    QString log() const {
        return "run/logs/" + id + ".log";
    }
};

namespace Registry {
inline const QList<ToolSpec> tools = {
#ifdef Q_OS_WIN
    {"atomic", "Atomic Engine", {}, "https://github.com/AtomicBot-ai/atomic-engine/releases/", "atomic-engine",
     "AtomicBot-ai/atomic-engine", "qrc:/qml/engines/LocalOptions.qml", {}, {}},
    {"strata", "Strata", {}, "https://github.com/Niko1221/Strata/releases/", "strata",
     "Niko1221/Strata", "qrc:/qml/engines/LocalOptions.qml", {}, {}},
    {"llama", "llama.cpp", {}, "https://github.com/ggml-org/llama.cpp/releases/", "llama.cpp",
     "ggml-org/llama.cpp", "qrc:/qml/engines/LocalOptions.qml", {}, {}, true}};
#elif defined(Q_OS_LINUX)
    {"llama", "llama.cpp", "https://api.github.com/repos/ggml-org/llama.cpp/releases/latest",
     "https://github.com/ggml-org/llama.cpp/releases/", "ubuntu-x64.tar.gz", "ggml-org/llama.cpp", {}, "/usr/bin/python3", {}, true}};
#else
    {"splash", "Splash", "https://api.github.com/repos/incoai/splash/releases/latest",
     "https://github.com/incoai/splash/releases/", "arm64-macos26.tar.gz", "GitHub Releases",
     "qrc:/qml/engines/SplashOptions.qml", "engines/splash/python/bin/python3", "engines/splash/splash-control.py", true},
    {"llama", "llama.cpp", "https://api.github.com/repos/ggml-org/llama.cpp/releases/latest",
     "https://github.com/ggml-org/llama.cpp/releases/", "macos-arm64.tar.gz", "ggml-org/llama.cpp",
     "qrc:/qml/engines/LocalOptions.qml", "python3", "mac-llama.py", true}};
#endif
inline const ToolSpec &defaultTool() { return tools.constFirst(); }
inline const ToolSpec *find(const QString &id) {
    for (const auto &tool : tools)
        if (tool.id == id)
            return &tool;
    return nullptr;
}
inline const QString modelEndpoint = "https://hf-mirror.com/";
} // namespace Registry

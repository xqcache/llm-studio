#pragma once
#include "Protocol.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace Ipc {
inline QString daemonPath() {
    const auto dir = QCoreApplication::applicationDirPath();
#ifdef Q_OS_MACOS
    if (dir.endsWith(".app/Contents/MacOS"))
        return QDir::cleanPath(dir + "/../Helpers/modelisled");
#endif
#ifdef Q_OS_WIN
    const QString name = "/modelisled.exe";
#else
    const QString name = "/modelisled";
#endif
    // The desktop install places the headless tools in bin, separate from the GUI.
    if (!QFileInfo::exists(dir + name) && QFileInfo::exists(dir + "/bin" + name))
        return dir + "/bin" + name;
    return dir + name;
}

inline Data::Map ensure(bool automatic) {
    auto report = call({{"op","status"}});
    if (report.value("code").toInt() != 4) return report;
    QProcess daemon;
    daemon.setProgram(daemonPath());
    if (automatic) daemon.setArguments({"--auto"});
    daemon.setStandardInputFile(QProcess::nullDevice());
    daemon.setStandardOutputFile(QProcess::nullDevice());
    daemon.setStandardErrorFile(QProcess::nullDevice());
#ifdef Q_OS_WIN
    // A detached daemon must not retain inheritable handles to its caller's
    // redirected stdout/stderr. Pipeline readers otherwise never receive EOF.
    daemon.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) {
        a->inheritHandles = false;
        a->flags |= CREATE_NO_WINDOW;
        a->startupInfo->dwFlags &= ~STARTF_USESTDHANDLES;
    });
#endif
    if (!daemon.startDetached()) return error(1,"Cannot start modelisled");
    for (int i=0;i<60;++i) {
        QThread::msleep(50);
        report = call({{"op","status"}});
        if (report.value("code").toInt() != 4) return report;
    }
    return error(1,"Daemon unavailable. Check workspace and IPC permissions.");
}
}

#ifdef _WIN32
#include "engine/LocalInference.h"
#else
#include <sys/stat.h>
#endif
#include "engine/Studio.h"
#include "engine/UiLanguage.h"
#include "engine/DesktopDownloads.h"
#include "daemon/Start.h"
#include "engine/Tools.h"
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QNetworkProxyFactory>
#include <QLockFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>

int main(int argc, char** argv)
{
#ifndef _WIN32
    umask(0077);
#endif
    QGuiApplication app(argc, argv);
    QNetworkProxyFactory::setUseSystemConfiguration(true);
    QCoreApplication::setApplicationName("ModelIsle");
    QCoreApplication::setApplicationVersion(STUDIO_VERSION);
    QCoreApplication::setOrganizationName("Local");
    QQuickStyle::setStyle("Basic");
    if (!Data::initializeHome()) {
        qCritical() << "MODELISLE_HOME must point to a writable, absolute workspace directory";
        return 2;
    }
#ifdef _WIN32
    app.setWindowIcon(QIcon(":/resources/images/Studio.ico"));
    const auto args = app.arguments();
    if (args.size() == 3 && args[1] == "--local-service")
        return LocalBackend::supervise(args[2]);
    if (!QDir().mkpath(LocalBackend::runtime()))
        return 2;
#endif
    for (const auto &sub : Data::workspaceDirectories())
        if (!QDir().mkpath(Data::path(sub)))
            return 2;
    QLockFile lock(Data::path("run/desktop.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(50)) {
        qCritical() << "ModelIsle is already open";
        return 3;
    }
    const bool shared = QFileInfo(Ipc::daemonPath()).isExecutable();
    QLockFile writer(Data::path("run/studio.lock"));
    writer.setStaleLockTime(0);
    if (!writer.tryLock(250)) {
        // A running download must not prevent reopening the UI. An older
        // standalone desktop still holds this lock for its whole lifetime.
        QLockFile daemon(Data::path("run/llmsd.lock"));
        qint64 owner = 0, server = 0;
        if (!shared || !writer.getLockInfo(&owner,nullptr,nullptr) ||
            !daemon.getLockInfo(&server,nullptr,nullptr) || owner!=server) {
            qCritical() << "Workspace in use";
            return 3;
        }
    } else if (shared) writer.unlock();
    Tools tools;
    Library library(nullptr,shared);
    DesktopDownloads downloads(library);
    Studio studio(&library);
    if (shared) studio.images.share();
    QQmlApplicationEngine engine;
    UiLanguage language(studio, engine);
    engine.rootContext()->setContextProperty("toolsManager", &tools);
    engine.rootContext()->setContextProperty("studio", &studio);
    engine.rootContext()->setContextProperty("library", &library);
    engine.rootContext()->setContextProperty("transfer", &library.transfer);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    auto* root = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (!root)
        return 1;
    if (qEnvironmentVariableIsSet("LLM_STUDIO_SHOTS")) {
        auto dir = qEnvironmentVariable("LLM_STUDIO_SHOTS");
        int index = 0;
        auto* timer = new QTimer(&app);
        QObject::connect(timer, &QTimer::timeout, &app, [root, timer, dir, index]() mutable {
            auto image = root->grabWindow();
            if (image.isNull() || !image.save(dir + "/" + QString::number(index) + ".png")) {
                QCoreApplication::exit(4);
                return;
            }
            if (++index >= root->property("pageCount").toInt()) {
                timer->stop();
                QCoreApplication::exit(0);
            } else
                root->setProperty("page", index);
        });
        timer->start(550);
    }
    const int result = app.exec();
    if (studio.cleanEmptyHome) {
#ifdef Q_OS_WIN
        QDir().rmdir(LocalBackend::runtime());
#else
        const auto serviceLock = Data::path("run/splash.lock");
        if (QFileInfo(serviceLock).size()==0 && !QFileInfo(serviceLock).isSymLink())
            QFile::remove(serviceLock);
#endif
        lock.unlock();
        QDir().rmdir(Data::path("run"));
        QDir().rmdir(Data::home());
    }
    return result;
}

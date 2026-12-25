#include "Protocol.h"
#include "Ocr.h"
#include "Gateway.h"
#include "Downloads.h"
#ifdef STUDIO_IMAGE_QUEUE
#include "ImageQueue.h"
#endif
#include <QLocalServer>
#include <QNetworkProxyFactory>
#include <QSslSocket>
#ifndef Q_OS_WIN
#include <sys/stat.h>
#endif

using namespace Data;
int main(int argc, char **argv) {
#ifndef Q_OS_WIN
    umask(0077);
#endif
    QCoreApplication app(argc,argv);
    if (app.arguments().mid(1) == QStringList{"--version"}) {
        QTextStream(stdout) << "ModelIsle modelisled " STUDIO_VERSION << Qt::endl;
        return 0;
    }
    if (argc > 1 && app.arguments().mid(1) != QStringList{"--auto"}) return 2;
    if (!initializeHome(true)) return 1;
    for (const auto &dir : workspaceDirectories())
        if (!QDir().mkpath(path(dir))) return 1;
    QLockFile lock(path("run/llmsd.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) return 3;
#ifdef Q_OS_MACOS
    // Keep the TLS plugin bound to this process's Qt frameworks, even when
    // an app upgrade replaces the bundle before the first HTTPS request.
    (void)QSslSocket::supportsSsl();
#endif
    QNetworkProxyFactory::setUseSystemConfiguration(true);
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
#ifndef Q_OS_WIN
    if (QFileInfo(Ipc::endpoint()).exists()) {
        if (Ipc::call({{"op","status"}}).value("code").toInt() != 4) return 3;
        QLocalServer::removeServer(Ipc::endpoint());
    }
#endif
    if (!server.listen(Ipc::endpoint())) {
        qCritical().noquote() << server.errorString();
        return 1;
    }
    Instances instances;
    Gateway gateway(instances);
    Downloads downloads;
#ifdef STUDIO_IMAGE_QUEUE
    ImageQueue images;
    auto imageBusy=[&]{ return images.busy(); };
#else
    auto imageBusy=[] { return false; };
#endif
    QElapsedTimer idle;
    idle.start();
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &app, [&] {
#ifdef STUDIO_IMAGE_QUEUE
        instances.tick(images.generating());
        if (images.loaded()) idle.restart();
#else
        instances.tick(false);
#endif
        downloads.release();
        if (instances.busy() || downloads.busy() || gateway.running() || imageBusy()) idle.restart();
        if (argc > 1 && idle.hasExpired(60000)) app.quit();
    });
    timer.start(1000);
    auto handle = [&](const Map &req) -> Map {
        if (req.value("protocol").toInt() != Ipc::version) return Ipc::error(2,"Protocol mismatch");
        auto op = req.value("op").toString();
        if (op == "shutdown") {
            if (instances.busy() || downloads.busy() || gateway.running() || imageBusy()) return Ipc::error(3,"Stop instances and APIs, finish image jobs or pause transfers first");
            server.close();
            QTimer::singleShot(100, &app, &QCoreApplication::quit);
        }
        if (op == "status" || op == "observe" || op == "shutdown")
            return {{"running",op=="status"},{"pid",app.applicationPid()},{"version",STUDIO_VERSION},
                    {"systemWatts",instances.systemWatts},{"instances",instances.list()},{"gateway",gateway.command({{"action","status"}})}};
        if (op == "gateway") return gateway.command(req);
        if (op == "image") {
#ifdef STUDIO_IMAGE_QUEUE
            return images.command(req);
#else
            return Ipc::error(4,"Rebuild modelisled with Qt image codecs");
#endif
        }
        if (op == "watchDownloads") return downloads.snapshot();
        if (op == "download") {
            const auto result = downloads.command(req);
            downloads.release();
            return result;
        }
        return instances.command(req);
    };
    QObject::connect(&server, &QLocalServer::newConnection, &app, [&] {
        while (auto *socket = server.nextPendingConnection()) {
            socket->setReadBufferSize(Ipc::maxFrame+1);
            QObject::connect(socket,&QLocalSocket::disconnected,socket,&QObject::deleteLater);
            QTimer::singleShot(10000,socket,[socket]{
                if (!socket->property("submitted").toBool()) socket->abort();
            });
            auto receive = [&,socket] {
                if (socket->property("answered").toBool()) return;
                if (!socket->canReadLine() && socket->bytesAvailable() <= Ipc::maxFrame) return;
                socket->setProperty("answered",true);
                const auto header=socket->readLine(Ipc::maxFrame+1);
                const bool tooLarge = !header.endsWith('\n');
                auto req = tooLarge ? Map{} : QJsonDocument::fromJson(header).object().toVariantMap();
                if (req.value("op")=="ocr") {
                    idle.restart();
                    Ocr::receive(socket,instances,req);
                    return;
                }
                if (req.value("op")!="observe" && req.value("op")!="watchDownloads" &&
                    req.value("action")!="watch" && req.value("action")!="toolStatus") idle.restart();
                auto result = tooLarge ? Ipc::error(2,"Frame too large") : handle(req);
                auto data = Ipc::frame(result);
                socket->write(data.size() > Ipc::maxFrame ? Ipc::frame(Ipc::error(1,"Response too large")) : data);
                socket->disconnectFromServer();
            };
            QObject::connect(socket,&QLocalSocket::readyRead,socket,receive);
            receive();
        }
    });
    return app.exec();
}

#pragma once
#include "core/Data.h"
#include <QLocalSocket>

namespace Ipc {
inline constexpr int version = 1;
inline constexpr int maxFrame = 65536;
// Keep the v1 endpoint and run/llmsd.lock stable across executable renames.
// An older running daemon must remain reachable and retain its exclusive lock.
inline QString endpoint() {
#ifdef Q_OS_WIN
    return "llms-" + Data::digest(Data::home().toCaseFolded()).left(32);
#else
    return Data::path("run/llms.sock");
#endif
}
inline QString archiveKey(const Data::Map &info) {
    auto key = info.value("modelId").toString();
#ifdef Q_OS_WIN
    key = info.value("engine").toString() + "-" + key;
#endif
    return key + "/" + info.value("model").toString();
}
inline QByteArray frame(Data::Map message) {
    message["protocol"] = version;
    return QJsonDocument::fromVariant(message).toJson(QJsonDocument::Compact) + '\n';
}
inline Data::Map error(int code, const QString &message) {
    return {{"code",code},{"error",message}};
}
inline Data::Map call(const Data::Map &request) {
    QLocalSocket socket;
    socket.connectToServer(endpoint());
    if (!socket.waitForConnected(1000)) return error(4,"Daemon unavailable");
    const auto bytes = frame(request);
    if (bytes.size() > maxFrame) return error(2,"Request exceeds 64 KiB");
    if (socket.write(bytes) != bytes.size()) return error(1,socket.errorString());
    QDeadlineTimer deadline(5000);
    while (!socket.canReadLine()) {
        if (deadline.hasExpired() || socket.bytesAvailable() >= maxFrame ||
            !socket.waitForReadyRead(int(deadline.remainingTime()))) return error(1,"No complete daemon response");
    }
    auto response = QJsonDocument::fromJson(socket.readLine(maxFrame)).object().toVariantMap();
    if (response.value("protocol").toInt() != version) return error(1,"Incompatible daemon protocol");
    return response;
}
}

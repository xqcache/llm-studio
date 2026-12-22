#pragma once
#include <QtNetwork>

namespace ToolNetwork {
#ifdef Q_OS_WIN
// Ask Windows for the actual URL, including every redirect to a release CDN.
// Preserve PAC DIRECT decisions, bypass rules and proxy order. Never append
// a direct route on failure or change the application's model/loopback route.
class SystemProxy final : public QNetworkProxyFactory {
  public:
    QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery &query) override {
        const auto host = query.peerHostName();
        if (host.compare("localhost", Qt::CaseInsensitive) == 0 || QHostAddress(host).isLoopback())
            return {QNetworkProxy(QNetworkProxy::NoProxy)};
        return systemProxyForQuery(query);
    }
};
#endif

inline void configure(QNetworkAccessManager &manager) {
#ifdef Q_OS_WIN
    manager.clearConnectionCache();
    if (!manager.proxyFactory())
        manager.setProxyFactory(new SystemProxy);
#else
    Q_UNUSED(manager)
#endif
}

inline void prepare(QNetworkRequest &request) {
    request.setRawHeader("User-Agent", "LLM-Studio");
#ifdef Q_OS_WIN
    // Keep CONNECT tunnels compatible with proxies that mishandle HTTP/2.
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
#endif
}

inline QString error(const QNetworkReply *reply) {
    if (reply->error() == QNetworkReply::ProxyAuthenticationRequiredError)
        return QStringLiteral("系统代理要求身份验证，请检查代理登录状态");
    if (reply->error() >= QNetworkReply::ProxyConnectionRefusedError &&
        reply->error() <= QNetworkReply::UnknownProxyError)
        return QStringLiteral("无法连接系统代理，请检查代理服务和端口。") + reply->errorString();
    return reply->errorString();
}
}

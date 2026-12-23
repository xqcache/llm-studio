#pragma once
#include "ToolNetwork.h"
#include "core/Data.h"

namespace DownloadRoute {
// Stored tasks from earlier versions use a boolean. Never turn a malformed
// override into an implicit request via a different connection.
inline QString resolve(const QVariant &overrideValue, bool tool = false) {
    if (!overrideValue.isValid() || (overrideValue.typeId()==QMetaType::QString && overrideValue.toString().isEmpty()))
        return tool || Data::modelProxy(Data::settings()) ? "system" : "direct";
    if (overrideValue.typeId()==QMetaType::Bool) return overrideValue.toBool() ? "system" : "direct";
    if (overrideValue.typeId()!=QMetaType::QString) return {};
    const QString value = overrideValue.toString().trimmed();
    if (value=="direct" || value=="system") return value;
    const QUrl url(value,QUrl::StrictMode);
    if (!url.isValid() || (url.scheme()!="http" && url.scheme()!="socks5") ||
        url.host().isEmpty() || url.port()<1 || url.port()>65535 ||
        value.contains('@') || url.hasQuery() || url.hasFragment() ||
        (!url.path().isEmpty() && url.path()!="/")) return {};
    return url.toString(QUrl::RemovePath);
}
inline bool apply(QNetworkAccessManager &manager, const QString &route, bool tool = false) {
    if (route.isEmpty() || resolve(route,tool)!=route) return false;
    if (manager.property("studioRoute").toString()==route) return true;
    manager.clearConnectionCache();
    if (route=="system") {
        manager.setProxy(QNetworkProxy::DefaultProxy);
        if (tool) ToolNetwork::configure(manager);
    } else if (route=="direct") {
        manager.setProxy(QNetworkProxy::NoProxy);
    } else {
        const QUrl url(route);
        manager.setProxy(QNetworkProxy(url.scheme()=="http" ? QNetworkProxy::HttpProxy :
                      QNetworkProxy::Socks5Proxy,url.host(),quint16(url.port())));
    }
    manager.setProperty("studioRoute",route);
    return true;
}
// Child package installers must not inherit a proxy from a previous job.
inline QProcessEnvironment environment(QString route) {
    auto env = QProcessEnvironment::systemEnvironment();
    if (route=="system") return env;
    for (auto name : {"http_proxy","https_proxy","all_proxy","no_proxy"}) {
        env.remove(name);
        env.remove(QString::fromLatin1(name).toUpper());
    }
    if (route=="direct") env.insert("NO_PROXY","*");
    else for (auto name : {"HTTP_PROXY","HTTPS_PROXY","ALL_PROXY"}) env.insert(name,route);
    return env;
}
}

#pragma once
#include "Console.h"
#include "network/DownloadRoute.h"

namespace Cli {
// A bare --proxy keeps its original meaning (system). Require the scheme
// for a custom endpoint, including when it appears after a model argument.
inline QString takeRoute(QStringList &args, bool tool, QString flag = "--proxy") {
    QString route;
    auto set = [&](const QString &raw) {
        if (!route.isEmpty()) fail(2,"Conflicting download routes");
        if (!raw.isEmpty()) route = DownloadRoute::resolve(raw,tool);
        if (route.isEmpty()) fail(2,"Expected system, direct, http://host:port or socks5://host:port (no credentials)");
    };
    for (int i=0;i<args.size();) {
        const auto token = args.at(i);
        if (token=="--direct" && flag=="--proxy") {
            args.removeAt(i);
            set("direct");
        } else if (token.startsWith(flag+"=")) {
            args.removeAt(i);
            set(token.mid(flag.size()+1));
        } else if (token==flag) {
            args.removeAt(i);
            auto next = args.value(i);
            if (flag=="--tool-proxy" || next=="direct" || next=="system" || next.contains("://")) {
                if (i>=args.size()) fail(2,"Missing proxy address");
                set(args.takeAt(i));
            } else set("system");
        } else ++i;
    }
    if (!route.isEmpty()) return route;
    return tool || modelProxy(readConfig("config/settings.json")) ? "system" : "direct";
}
}

#pragma once
#include "network/ToolNetwork.h"
#include <functional>

// Resolve only upstream tags and exact platform assets. GitHub's page displays
// rounded sizes, so obtain the byte count through HEAD before starting Transfer.
namespace ImageRelease {
using Asset = QVariantMap;
inline QString repo(const QString &engine) {
    return engine == "mlx" ? "astral-sh/uv" : "leejet/stable-diffusion.cpp";
}
inline QString base(const QString &engine) { return "https://github.com/" + repo(engine) + "/releases/"; }
inline bool tagOK(QString tag) {
    static const QRegularExpression pattern(R"(\A[A-Za-z0-9][A-Za-z0-9._-]{0,100}\z)");
    return pattern.match(tag).hasMatch();
}
inline bool matches(QString engine, QString file) {
    if (engine == "mlx")
        return file == "uv-aarch64-apple-darwin.tar.gz";
#ifdef Q_OS_WIN
    static const QRegularExpression package(R"(\Asd-[\w.-]+-bin-win-vulkan-x64\.zip\z)");
#else
    static const QRegularExpression package(R"(\Asd-[\w.-]+-bin-Darwin-[\w.-]+-arm64\.zip\z)",
                                            QRegularExpression::CaseInsensitiveOption);
#endif
    return engine == "sd" && package.match(file).hasMatch();
}
inline Asset pageAsset(QString engine, QString tag, const QByteArray &html) {
    if (!tagOK(tag))
        return {};
    auto prefix = base(engine) + "download/" + tag + "/";
    QRegularExpression link("href=\"" + QRegularExpression::escape(QUrl(prefix).path()) +
                            "([A-Za-z0-9._-]+)\"");
    static const QRegularExpression digest(R"(>sha256:([a-f0-9]{64})</span>)");
    Asset selected;
    for (const auto &part : QString::fromUtf8(html).split("</li>")) {
        auto row = part.mid(part.lastIndexOf("<li "));
        auto file = link.match(row).captured(1);
        if (!matches(engine, file))
            continue;
        auto hash = digest.match(row).captured(1);
        if (!selected.isEmpty() || row.count("href=") != 1 || row.count(digest) != 1 || hash.isEmpty())
            return {};
        selected = {{"url", prefix + file}, {"sha256", hash}, {"version", tag}};
    }
    return selected;
}
inline Asset apiAsset(QString engine, QJsonObject release) {
    auto tag = release["tag_name"].toString();
    if (!tagOK(tag) || release["draft"].toBool() || release["prerelease"].toBool())
        return {};
    for (auto item : release["assets"].toArray()) {
        auto a = item.toObject();
        auto file = a["name"].toString();
        auto digest = a["digest"].toString();
        auto url = base(engine) + "download/" + tag + "/" + file;
        auto size = a["size"].toInteger();
        if (matches(engine, file) && a["browser_download_url"] == url && size > 0 &&
            digest.contains(QRegularExpression("\\Asha256:[a-f0-9]{64}\\z")))
            return {{"url", url}, {"sha256", digest.mid(7)}, {"size", size}, {"version", tag}};
    }
    return {};
}
class Lookup final : public QObject {
    QNetworkAccessManager &net;
    const QString engine;
    std::function<void(Asset, QString)> callback;
    void finish(Asset a, QString error = {}) {
        deleteLater();
        callback(a, error);
    }
    void request(QString url, std::function<void(QNetworkReply *)> complete, bool head = false) {
        QNetworkRequest r{QUrl(url)};
        r.setTransferTimeout(18000);
        ToolNetwork::prepare(r);
        auto reply = head ? net.head(r) : net.get(r);
        connect(reply, &QNetworkReply::finished, this, [reply, complete] {
            reply->deleteLater();
            complete(reply);
        });
    }
    void api() {
        request("https://api.github.com/repos/" + repo(engine) + "/releases/latest", [this](auto reply) {
            auto asset = apiAsset(engine, QJsonDocument::fromJson(reply->readAll()).object());
            if (!reply->error() && !asset.isEmpty())
                return finish(asset);
            if (reply->error() >= QNetworkReply::ProxyConnectionRefusedError &&
                reply->error() <= QNetworkReply::UnknownProxyError)
                return finish({}, ToolNetwork::error(reply));
            auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            finish({}, status == 403 || status == 429
                           ? "GitHub 限制了访问，官方发布页也未能核实安装包，请稍后重试。"
                           : "无法核实官方发行包、大小或 SHA-256，请检查网络后重试。");
        });
    }
    void assets(QString tag) {
        request(base(engine) + "expanded_assets/" + tag, [this, tag](auto reply) {
            auto a = pageAsset(engine, tag, reply->readAll());
            if (reply->error() || a.isEmpty())
                return api();
            request(
                a["url"].toString(),
                [this, a](auto head) mutable {
                    auto bytes = head->header(QNetworkRequest::ContentLengthHeader).toLongLong();
                    if (head->error() || bytes <= 0)
                        return api();
                    a["size"] = bytes;
                    a["source"] = "官网发布页";
                    finish(a);
                },
                true);
        });
    }

  public:
    Lookup(QNetworkAccessManager &manager, QString key, std::function<void(Asset, QString)> done)
        : QObject(&manager), net(manager), engine(key), callback(std::move(done)) {}
    void start() {
        request(
            base(engine) + "latest",
            [this](auto reply) {
                QString prefix = base(engine) + "tag/";
                auto url = reply->url().toString(QUrl::RemoveQuery | QUrl::RemoveFragment);
                auto tag = url.mid(prefix.size());
                if (reply->error() || !url.startsWith(prefix) || !tagOK(tag))
                    return api();
                assets(tag);
            },
            true);
    }
};
} // namespace ImageRelease

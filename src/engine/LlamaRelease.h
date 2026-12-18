#pragma once
#include "Registry.h"
#include <QtCore>

namespace LlamaRelease {
inline bool buildTag(const QString &tag) {
    static const QRegularExpression rx(R"(\Ab[0-9]{1,9}\z)");
    return rx.match(tag).hasMatch();
}

// A stable release may publish only nightly-tag.txt. Never select an arbitrary nightly.
inline QVariantMap asset(const ToolSpec &spec, const QJsonObject &release, const QString &pinned = {}) {
    const auto tag = release.value("tag_name").toString();
    static const QRegularExpression stable(R"(\Av[0-9]+\.[0-9]+\.[0-9]+\z)");
    static const QRegularExpression digest(R"(\Asha256:[a-f0-9]{64}\z)");
    if (release.value("draft").toBool(true)) return {};
    if (pinned.isEmpty()) {
        if (release.value("prerelease").toBool(true) || (!buildTag(tag) && !stable.match(tag).hasMatch()))
            return {};
    } else if (tag != pinned || !buildTag(tag)) return {};

    const bool marker = !buildTag(tag);
    const auto name = marker ? QString("nightly-tag.txt") : "llama-" + tag + "-bin-" + spec.pkg;
    const auto url = spec.release + "download/" + tag + "/" + name;
    for (const auto &v : release.value("assets").toArray()) {
        const auto a = v.toObject();
        const auto hash = a.value("digest").toString();
        const auto size = a.value("size").toInteger();
        if (a.value("name") != name || a.value("browser_download_url") != url ||
            !digest.match(hash).hasMatch() || size <= 0 || size > (marker ? 64LL : 4LL*1024*1024*1024))
            continue;
        return {{"version",tag},{"tag",tag},{"sha256",hash.mid(7)},{"size",size},{"url",url},{"marker",marker}};
    }
    return {};
}

inline QString pinnedTag(const QVariantMap &marker, const QByteArray &bytes) {
    if (bytes.size() != marker.value("size").toLongLong() ||
        QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex() != marker.value("sha256").toByteArray())
        return {};
    const auto tag = QString::fromLatin1(bytes.trimmed());
    return buildTag(tag) ? tag : QString();
}
}

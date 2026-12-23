#pragma once
#include "core/Data.h"
#include "engine/Registry.h"

namespace DraftFiles {
using namespace Data;
inline const QString prefix = "_shared/DFlash2/";
inline const QStringList parts{"config.json", "model.safetensors"};
inline QString modelsRoot() { return settings().value("models").toString(); }
inline bool validFolder(const QString &folder) {
    if (!folder.startsWith(prefix) || folder.count('/') != 2 || !under(modelsRoot(), folder))
        return false;
    for (const auto &name : parts + QStringList{"studio-draft.json"})
        if (!under(modelsRoot(), folder + "/" + name))
            return false;
    return true;
}
inline Map manifest(const QString &folder) {
    if (!validFolder(folder)) return {};
    QFile file(modelsRoot() + "/" + folder + "/studio-draft.json");
    if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024) return {};
    auto data = QJsonDocument::fromJson(file.readAll()).object().toVariantMap();
    return data.value("folder") == folder ? data : Map{};
}
inline bool hexHash(const QString &value, int size) {
    static const QRegularExpression hex("^[a-f0-9]+$");
    return value.size() == size && hex.match(value).hasMatch();
}
inline Map package(const Map &meta, const QString &repo, QString folder) {
    const auto rev = meta.value("sha").toString();
    if (!safeRepo(repo) || meta.value("id") != repo || !hexHash(rev,40)) return {};
    if (folder.isEmpty()) folder = prefix + "pkg-" + digest(repo + "/" + rev).left(24);
    if (!folder.startsWith(prefix) || folder.count('/') != 2 || !safe(folder)) return {};
    List files;
    qint64 bytes = 0;
    auto missing = parts;
    for (const auto &v : meta.value("siblings").toList()) {
        const auto f = v.toMap();
        const auto name = f.value("rfilename").toString();
        if (!missing.removeOne(name)) continue;
        const auto hash = f.value("lfs").toMap().value("sha256").toString();
        const auto blob = f.value("blobId").toString();
        const auto size = f.value("size",f.value("lfs").toMap().value("size")).toLongLong();
        if (size <= 0 || size > (1LL << 40) || (!hexHash(hash,64) &&
            !(name == "config.json" && hash.isEmpty() && hexHash(blob,40) && size <= 1024*1024))) return {};
        files << Map{{"path",folder + "/" + name},{"size",size},{"sha256",hash},
                     {"gitBlob",hash.isEmpty() ? blob : QString()},
                     {"url",Registry::modelEndpoint + repo + "/resolve/" + rev + "/" + name}};
        bytes += size;
    }
    if (!missing.isEmpty()) return {};
    return {{"folder",folder},{"repo",repo},{"revision",rev},{"bytes",bytes},{"files",files}};
}
} // namespace DraftFiles

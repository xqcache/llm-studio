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
    if (!under(home(),"models") || !validFolder(folder)) return {};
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
// Compare the two payloads, not the repository revision (which includes README edits).
inline Map changes(const Map &local, const Map &target) {
    const auto folder = local.value("folder").toString();
    if (target.isEmpty() || !validFolder(folder) || local.value("repo")!=target.value("repo")) return {};
    QMap<QString,Map> files;
    for (const auto &v : local.value("files").toList()) {
        const auto f = v.toMap();
        files.insert(f.value("path").toString(),f);
    }
    QStringList names;
    qint64 bytes = 0;
    for (const auto &v : target.value("files").toList()) {
        const auto f = v.toMap();
        const auto name = f.value("path").toString().section('/',-1);
        const auto rel = folder+"/"+name;
        const auto saved = files.value(rel);
        const auto hash = saved.value("sha256").toString();
        const auto blob = saved.value("gitBlob").toString();
        if (!hexHash(hash,64) && !(name=="config.json" && hash.isEmpty() && hexHash(blob,40))) return {};
        const auto size = f.value("size").toLongLong();
        const QFileInfo disk(modelsRoot()+"/"+rel);
        if (!disk.isFile() || disk.size()!=size || saved.value("size").toLongLong()!=size ||
            hash!=f.value("sha256").toString() || (hash.isEmpty() && blob!=f.value("gitBlob").toString())) {
            names << name;
            bytes += size;
        }
    }
    return {{"changedFiles",names},{"bytes",bytes},{"available",!names.isEmpty()}};
}

// Only transport the two pinned descriptors. The daemon reconstructs every URL
// and destination from the registered source, never from client-supplied paths.
inline Map metadata(const Map &target) {
    List siblings;
    for (const auto &v : target.value("files").toList()) {
        const auto f = v.toMap();
        siblings << Map{{"rfilename",f.value("path").toString().section('/',-1)},{"size",f.value("size")},
                        {"lfs",Map{{"sha256",f.value("sha256")}}},{"blobId",f.value("gitBlob")}};
    }
    return {{"id",target.value("repo")},{"sha",target.value("revision")},{"siblings",siblings}};
}

inline Map updatePlan(const Map &model, const Map &remote) {
    const auto old = manifest(model.value("draft").toString());
    const auto repo = old.value("repo").toString();
    if (old.isEmpty() || model.value("managedExternally").toBool() || !hexHash(old.value("revision").toString(),40)) return {};
    const auto target = package(remote,repo,{});
    auto plan = changes(old,target);
    if (plan.isEmpty()) return {};
    const auto existing = manifest(target.value("folder").toString());
    const bool reuse = plan.value("available").toBool() && existing.value("revision")==target.value("revision") &&
                       !changes(existing,target).value("available",true).toBool();
    if (reuse) plan["bytes"] = 0;
    plan["reuse"] = reuse;
    plan["current"] = old.value("revision");
    plan["target"] = target;
    const auto snapshot = QJsonDocument::fromVariant(List{model,old,plan}).toJson(QJsonDocument::Compact);
    plan["base"] = digest(QString::fromUtf8(snapshot));
    return plan;
}
} // namespace DraftFiles

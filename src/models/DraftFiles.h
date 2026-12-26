#pragma once
#include "core/Data.h"
#include "engine/Registry.h"

namespace DraftFiles {
using namespace Data;
inline const QString prefix = "_shared/DFlash2/";
inline const QStringList parts{"config.json", "model.safetensors"};
// Keep legacy Splash catalogs and controller scripts readable without migration.
inline QString binding(const Map &model, const QString &engine) {
    return engine=="splash" ? model.value("draft").toString()
                            : model.value("draftBindings").toMap().value(engine).toString();
}
inline Map bindings(const Map &model) {
    auto result=model.value("draftBindings").toMap();
    if (!binding(model,"splash").isEmpty()) result["splash"]=binding(model,"splash");
    return result;
}
inline void bindTo(Map &model,const QString &engine,const QString &folder) {
    if (engine=="splash") {
        if (folder.isEmpty()) model.remove("draft");
        else model["draft"]=folder;
    } else {
        auto links=model.value("draftBindings").toMap();
        if (folder.isEmpty()) links.remove(engine);
        else links[engine]=folder;
        model["draftBindings"]=links;
    }
}
inline QString format(const QString &engine) {
    if (engine=="llama") return "GGUF";
    if (engine=="splash") return "Safetensors";
    return {};
}
inline List engines() {
    List result;
    for (const auto &tool:Registry::tools)
        if (!format(tool.id).isEmpty())
            result << Map{{"id",tool.id},{"name",tool.display},{"format",format(tool.id)}};
    return result;
}
inline QStringList payload(const Map &pkg) {
    return pkg.value("engine")=="llama" ? QStringList{"draft.gguf"} : parts;
}
inline QString modelsRoot() { return settings().value("models").toString(); }
inline bool validFolder(const QString &folder) {
    if (!folder.startsWith(prefix) || folder.count('/') != 2 || !under(modelsRoot(), folder))
        return false;
    for (const auto &name : parts + QStringList{"studio-draft.json","draft.gguf"})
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
inline bool draftName(const QString &name) {
    static const QRegularExpression rx(R"((^|[-_./ ])(dflash[-_]?2|drafter|draft|assistant)(?=[-_. /]|$))",
                                        QRegularExpression::CaseInsensitiveOption);
    return rx.match(name).hasMatch();
}
inline bool ggufName(const QString &repo,const QString &file) {
    static const QRegularExpression excluded(R"((mmproj|projector|lora|-\d{5}-of-\d{5}))",QRegularExpression::CaseInsensitiveOption);
    return safe(file) && file.endsWith(".gguf",Qt::CaseInsensitive) && !excluded.match(file).hasMatch() &&
           (draftName(file) || draftName(repo.section('/',-1)));
}
inline Map selectedPackage(const Map &meta,const QString &engine,const QString &file) {
    const auto repo=meta.value("id").toString(), rev=meta.value("sha").toString();
    if (!safeRepo(repo) || !hexHash(rev,40)) return {};
    if (engine=="splash" && file=="model.safetensors") return package(meta,repo,{});
    if (engine!="llama" || !ggufName(repo,file)) return {};
    // Some repositories contain both the base weights and a named sidecar.
    if (!draftName(file)) {
        for (const auto &v:meta.value("siblings").toList()) {
            const auto name=v.toMap().value("rfilename").toString();
            if (ggufName({},name)) return {};
        }
    }
    const auto folder=prefix+"pkg-"+digest(repo+"/"+rev+"/"+file).left(24);
    Map result;
    for (const auto &v:meta.value("siblings").toList()) {
        const auto f=v.toMap();
        if (f.value("rfilename")!=file) continue;
        const auto lfs=f.value("lfs").toMap();
        const auto sha=lfs.value("sha256").toString();
        const auto n=f.value("size",lfs.value("size")).toLongLong();
        if (!result.isEmpty() || !hexHash(sha,64) || n<=0 || n>(1LL<<40)) return {};
        Map desc{{"path",folder+"/draft.gguf"},{"size",n},{"sha256",sha},
                 {"url",Registry::modelEndpoint+repo+"/resolve/"+rev+"/"+file}};
        result={{"folder",folder},{"repo",repo},{"revision",rev},{"engine",engine},
                {"sourceFile",file},{"bytes",n},{"files",List{desc}}};
    }
    return result;
}
inline Map corresponding(const Map &local,const Map &remote) {
    if (remote.value("id")!=local.value("repo")) return {};
    return selectedPackage(remote,local.value("engine","splash").toString(),
                           local.value("sourceFile","model.safetensors").toString());
}
inline QString ggufPath(const Map &model) {
    const auto folder=binding(model,"llama");
    const auto pkg=manifest(folder);
    if (pkg.value("engine")!="llama" || pkg.value("files").toList().size()!=1) return {};
    const auto f=pkg.value("files").toList().first().toMap();
    const QFileInfo disk(modelsRoot()+"/"+folder+"/draft.gguf");
    if (f.value("path")!=folder+"/draft.gguf" || !hexHash(f.value("sha256").toString(),64) ||
        !disk.isFile() || disk.size()<=0 || disk.size()!=f.value("size").toLongLong()) return {};
    return disk.absoluteFilePath();
}
// Compare the pinned payloads, not the repository revision (which includes README edits).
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
        siblings << Map{{"rfilename",target.value("sourceFile",f.value("path").toString().section('/',-1))},{"size",f.value("size")},
                        {"lfs",Map{{"sha256",f.value("sha256")}}},{"blobId",f.value("gitBlob")}};
    }
    return {{"id",target.value("repo")},{"sha",target.value("revision")},{"siblings",siblings}};
}

inline Map updatePlan(const Map &model, const Map &remote, const Map &choice={}) {
    if (!choice.isEmpty()) {
        const auto engine=choice.value("engine").toString();
        const auto file=choice.value("file").toString();
        if (!Registry::find(engine) || model.isEmpty() || model.value("managedExternally").toBool()) return {};
        auto target=selectedPackage(remote,engine,file);
        if (target.isEmpty()) return {};
        const auto current=binding(model,engine);
        const auto old=manifest(current);
        const auto folder=choice.value("local",target.value("folder")).toString();
        const auto saved=manifest(folder);
        const bool reuse=saved.value("revision")==target.value("revision") &&
            saved.value("sourceFile")==target.value("sourceFile") &&
            !changes(saved,target).value("available",true).toBool();
        if (choice.contains("local") && !reuse) return {};
        if (reuse) {
            auto files=target.value("files").toList();
            for (auto &v:files) {
                auto f=v.toMap();
                f["path"]=folder+"/"+f.value("path").toString().section('/',-1);
                v=f;
            }
            target["folder"]=folder;
            target["files"]=files;
        }
        const bool same=old.value("repo")==target.value("repo") &&
                        old.value("sourceFile")==target.value("sourceFile");
        const auto delta=same ? changes(old,target) : Map{};
        Map plan{{"choice",choice},{"target",target},{"reuse",reuse},{"current",old.value("revision")},
                 {"available",delta.value("available",true)},
                 {"changedFiles",delta.value("changedFiles",payload(target))},
                 {"bytes",reuse ? QVariant(0) : delta.value("bytes",target.value("bytes"))}};
        const auto snapshot=QJsonDocument::fromVariant(List{model,old,plan}).toJson(QJsonDocument::Compact);
        plan["base"]=digest(QString::fromUtf8(snapshot));
        return plan;
    }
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

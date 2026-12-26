#include "Library.h"
#include "DraftFiles.h"
#include "DraftSources.h"
#include "Removal.h"
#include "network/DownloadRoute.h"
#include "engine/Registry.h"
#include <QtConcurrent>

using namespace Data;
using namespace DraftFiles;
namespace {
QStringList references(const List &models, const QString &folder) {
    QStringList names;
    for (const auto &v : models) {
        const auto m = v.toMap();
        for (const auto &link : bindings(m))
            if (!link.toString().compare(folder, Qt::CaseInsensitive))
            names << m.value("repo").toString() + " · " + m.value("quant").toString();
    }
    return names;
}
}

QString Library::suggestedDraft(QString name) const {
    if (name == "Qwen3.5-122B-A10B") return "incoai/Ornith-1.5-122B-DFlash2";
    if (name.isEmpty() || name == "Xiaomi-OCR-0" || family(name) != name) return {};
    return "incoai/" + name + "-DFlash2";
}

bool Library::draftReady(const QString &folder) {
    if (!validFolder(folder)) return false;
    for (const auto &name : payload(manifest(folder))) {
        QFileInfo f(modelsRoot() + "/" + folder + "/" + name);
        if (!f.isFile() || f.size() <= 0) return false;
    }
    return true;
}

List Library::drafts() const {
    List result;
    const auto root = modelsRoot();
    if (!under(root, "_shared/DFlash2")) return {};
    const auto dirs = QDir(root + "/" + prefix).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const auto &dir : dirs) {
        const auto folder = prefix + dir;
        if (!validFolder(folder)) continue;
        const auto info = manifest(folder);
        qint64 bytes = 0;
        for (const auto &name : payload(info)) bytes += QFileInfo(root + "/" + folder + "/" + name).size();
        if (!bytes && info.isEmpty() && references(items, folder).isEmpty()) continue;
        result << Map{{"folder",folder},{"name",info.value("repo",dir)},{"repo",info.value("repo",suggestedDraft(dir))},
                      {"engine",info.value("engine","splash")},{"revision",info.value("revision","")},{"ready",draftReady(folder)},{"bytes",bytes},
                      {"references",references(items,folder)}};
    }
    return result;
}

Map Library::draftPackage(const Map &meta, const QString &repo, QString folder) {
    return DraftFiles::package(meta,repo,folder);
}

List Library::draftEngines() const { return DraftFiles::engines(); }

void Library::findDraftSources(QString id,QString engine,QString query,bool offline) {
    const auto model=find(id);
    const auto serial=++sourceGeneration;
    const auto route=DownloadRoute::resolve({});
    auto *watcher=new QFutureWatcher<Map>(this);
    connect(watcher,&QFutureWatcher<Map>::finished,this,[this,watcher,serial,id,engine,model]{
        watcher->deleteLater();
        if (serial!=sourceGeneration) return;
        emit sourcesFound(id,engine,find(id)==model ? watcher->result() : Map{{"error","Model changed"}});
    });
    watcher->setFuture(QtConcurrent::run(DraftSources::search,model,engine,query,route,offline));
}

void Library::useDraftSource(QString id,Map row,QString route) {
    const auto model=find(id);
    const auto plan=DraftSources::review(model,row);
    const auto resolved=DownloadRoute::resolve(route);
    if (waiting || submitting() || transfer.contains(id) || resolved.isEmpty() ||
        !plan.value("available").toBool() || ModelRemoval::restricted(id)) {
        emit message("组件清单或关联已变化，请重新检查");
        return;
    }
    startDraft(plan.value("target").toMap(),model,resolved,plan);
}

void Library::searchDrafts(QString query) {
    query = query.trimmed();
    if (query.contains('/')) {
        inspectDraft(query);
        return;
    }
    if (waiting || transfer.busy()) return;
    preview.clear();
    emit draftsChanged();
    // The hub matches substrings, so filter the family locally for DFlash2-only results.
    get("?search=DFlash2&limit=500&sort=downloads&direction=-1", [this,query](QJsonDocument doc) {
        QStringList repos;
        for (const auto &v : doc.array()) {
            const auto repo = v.toObject().value("id").toString();
            if (safeRepo(repo) && repo.contains("DFlash2",Qt::CaseInsensitive) &&
                (query.isEmpty() || repo.contains(query,Qt::CaseInsensitive)))
                repos << repo;
        }
        if (repos.isEmpty()) emit message("未找到匹配的 DFlash2，可直接输入作者/仓库");
        else emit draftResults(repos);
    });
}

void Library::inspectDraft(QString repo) {
    if (waiting || transfer.busy()) return;
    preview.clear();
    emit draftsChanged();
    repo = repo.trimmed();
    if (!safeRepo(repo)) {
        emit message("请输入完整的 DFlash2 仓库名（作者/仓库）");
        return;
    }
    get("/" + repo + "?blobs=true", [this,repo](QJsonDocument doc) {
        preview = draftPackage(doc.object().toVariantMap(),repo);
        if (preview.isEmpty()) {
            emit message("仓库缺少可校验的 config.json 或 model.safetensors");
            return;
        }
        for (const auto &v : drafts()) {
            const auto item = v.toMap();
            if (item.value("engine")=="splash" && item.value("repo") == repo && item.value("revision") == preview.value("revision") &&
                item.value("ready").toBool()) preview["installed"] = true;
        }
        emit draftsChanged();
    });
}

void Library::installDraft(QString route) {
    if (waiting || transfer.busy() || preview.isEmpty() || preview.value("installed").toBool()) return;
    startDraft(preview,{},route);
}

bool Library::enqueueDraftUpdate(const QString &id, const Map &remote, const QString &base, const QVariant &proxy, const Map &choice) {
    const auto model = find(id);
    const auto route = DownloadRoute::resolve(proxy);
    if (model.isEmpty() || route.isEmpty() || waiting || transfer.contains(id)) return false;
    if (!restoring && ModelRemoval::restricted(id)) {
        emit message("请先停止使用该模型的实例");
        return false;
    }
    const auto plan = DraftFiles::updatePlan(model,remote,choice);
    if (plan.value("base")!=base || !plan.value("available").toBool()) return false;
    startDraft(plan.value("target").toMap(),model,route,plan);
    return transfer.contains(id);
}

void Library::startDraft(Map package, Map model, QString route, Map plan) {
    const bool reuse = plan.value("reuse").toBool();
    auto folder = package.value("folder").toString();
    if (!reuse && !model.isEmpty() && QFileInfo::exists(modelsRoot() + "/" + folder)) {
        // Repair a partial or damaged package alongside the old files, never in place.
        folder += "-" + QUuid::createUuid().toString(QUuid::Id128).left(10);
        package["folder"] = folder;
        List files;
        for (const auto &v : package.value("files").toList()) {
            auto f = v.toMap();
            f["path"] = folder + "/" + f.value("path").toString().section('/',-1);
            files << f;
        }
        package["files"] = files;
    }
    const QDir target(modelsRoot() + "/" + folder);
    if (!validFolder(folder) || (!reuse && target.exists() &&
        !target.isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))) {
        emit message("目标组件目录已存在或路径无效，请先检查本地文件");
        return;
    }
    Map job{{"id",model.isEmpty() ? "draft-" + digest(folder) : idOf(model)},
            {"repo",package.value("repo")},{"quant","DFlash2"},{"bindTarget",model},
            {"componentOnly",true},{"draftPackage",package},{"downloadProxyOverride",route}};
    auto files = package.value("files").toList();
    if (!plan.isEmpty()) {
        job["draftChoice"] = plan.value("choice");
        job["draftBase"] = plan.value("base");
        job["reuseDraft"] = reuse;
        const auto changes = plan.value("changedFiles").toStringList();
        const auto source = reuse ? folder : binding(model,package.value("engine","splash").toString());
        for (auto &entry : files) {
            auto file = entry.toMap();
            const auto name = file.value("path").toString().section('/',-1);
            if (reuse || !changes.contains(name)) file["localSource"] = modelsRoot()+"/"+source+"/"+name;
            entry = file;
        }
    }
    enqueue(job,files);
}

QString Library::draftFolder(Map model,QString engine) const { return binding(model,engine); }
void Library::unlinkDraft(QString id,QString engine) { bindDraft(id,{},engine); }

void Library::bindDraft(QString id, QString folder,QString engine) {
    if (format(engine).isEmpty() || ModelRemoval::restricted(id)) return;
    QLockFile writer(path("run/studio.lock"));
    if (!acquireWriter(writer)) return;
    Guard guard;
    auto next = items;
    if (!guard.locked || waiting || transfer.busy() || read("config/models.json").value("models").toList() != items ||
        (!folder.isEmpty() && (!draftReady(folder) || manifest(folder).value("engine","splash")!="splash"))) {
        emit message("组件不可用或有任务正在进行");
        return;
    }
    for (const auto &tool : Registry::tools) {
        if (!QFileInfo::exists(path(tool.record()))) continue;
        const auto running = read(tool.record()).value("key").toString();
        if (running.isEmpty() || running == id) {
            emit message("请先停止正在使用该模型的服务");
            return;
        }
    }
    for (auto &v : next) {
        auto m = v.toMap();
        if (id.isEmpty() || idOf(m) != id) continue;
        bindTo(m,engine,folder);
        v = m;
        if (!write("config/models.json",{{"models",next}})) break;
        items = next;
        emit changed();
        emit message(folder.isEmpty() ? "已解除关联，保留共享文件" : "已关联 DFlash2，请在 Splash 启动参数中确认开关");
        return;
    }
    emit message("无法保存模型关联");
}

void Library::removeDraft(QString folder) {
    QLockFile writer(path("run/studio.lock"));
    if (!acquireWriter(writer)) return;
    Guard guard;
    if (!guard.locked || waiting || transfer.busy() || !validFolder(folder) ||
        read("config/models.json").value("models").toList() != items || !references(items,folder).isEmpty()) {
        emit message("请先解除全部关联并结束当前任务");
        return;
    }
    QDir directory(modelsRoot() + "/" + folder);
    const auto entries = directory.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const auto &name : entries)
        if ((!payload(manifest(folder)).contains(name) && name != "studio-draft.json") || !QFileInfo(directory.filePath(name)).isFile()) {
            emit message("组件目录有其他文件，已取消删除");
            return;
        }
    if (!QFile::moveToTrash(directory.absolutePath())) {
        emit message("无法移到废纸篓，请检查目录权限");
        return;
    }
    preview.clear();
    emit draftsChanged();
    emit message("组件已移到废纸篓");
}

void Library::verifyDraft(QString folder) {
    if (waiting || transfer.busy() || !draftReady(folder)) {
        emit message("组件不完整或正在处理其他任务");
        return;
    }
    auto package = manifest(folder);
    if (package.isEmpty()) {
        if (preview.isEmpty() || preview.value("repo") != suggestedDraft(folder.section('/',-1))) {
            emit message("旧组件没有校验清单，请先查询对应仓库的最新版本");
            return;
        }
        package = preview;
    }
    checkFiles(folder,package,[this](bool ok) {
        emit message(ok ? "DFlash2 文件校验通过" : "组件与校验清单不一致，请检查版本或重新下载");
    });
}

void Library::checkFiles(QString folder, Map package, std::function<void(bool)> done) {
    const auto dir = modelsRoot() + "/" + folder + "/";
    note("正在校验 DFlash2…",true);
    auto *watcher = new QFutureWatcher<bool>(this);
    connect(watcher,&QFutureWatcher<bool>::finished,this,[this,watcher,done] {
        const auto ok = watcher->result();
        watcher->deleteLater();
        note("");
        done(ok);
    });
    watcher->setFuture(QtConcurrent::run([dir,package] {
        auto missing = payload(package);
        for (const auto &v : package.value("files").toList()) {
            const auto f = v.toMap();
            const auto name = f.value("path").toString().section('/',-1);
            if (!missing.removeOne(name)) return false;
            QFile file(dir + name);
            if (file.size() <= 0 || file.size() != f.value("size").toLongLong()) return false;
            const auto hash = f.value("sha256").toString();
            if (!hash.isEmpty()) {
                if (!hexHash(hash,64) || sha(file.fileName()) != hash) return false;
            } else {
                if (name != "config.json" || file.size() > 1024*1024 || !file.open(QIODevice::ReadOnly)) return false;
                const auto git = QByteArray("blob ") + QByteArray::number(file.size()) + '\0' + file.readAll();
                if (QCryptographicHash::hash(git,QCryptographicHash::Sha1).toHex() != f.value("gitBlob").toByteArray())
                    return false;
            }
        }
        return missing.isEmpty();
    }));
}

// Only exact target identifiers from the Splash publisher qualify for automatic linking.
// A shared vocabulary, a substring of the repo name or a parameter count alone is insufficient.
Map Library::matchDraft(const Map &model, const List &catalog) {
    const auto repo = model.value("repo").toString();
    if (!safeRepo(repo) || model.value("managedExternally").toBool()) return {};
    const auto bases = model.value("baseModels").toStringList();
    if (bases.size() > 1) return {};
    auto target = bases.isEmpty() ? repo : bases.first();
    // Known quantization lineage for older registry entries without a model card.
    if (bases.isEmpty() && repo.compare("SC117/Qwen4-35B-A3B-abliterated-UD-GGUF",Qt::CaseInsensitive) == 0)
        target = "unsloth/Qwen4-35B-A3B-GGUF";
    if (!safeRepo(target)) return {};
    auto name = target.section('/',-1);
    if (name.endsWith("-GGUF",Qt::CaseInsensitive)) name.chop(5);
    Map match;
    for (const auto &v : catalog) {
        const auto card = v.toMap();
        const auto id = card.value("id").toString();
        if (!safeRepo(id) || !id.startsWith("incoai/") ||
            id.section('/',-1).compare(name + "-DFlash2",Qt::CaseInsensitive) ||
            !hexHash(card.value("sha").toString(),40)) continue;
        const auto base = card.value("cardData").toMap().value("base_model");
        const QStringList sources = base.typeId() == QMetaType::QString ? QStringList{base.toString()} : base.toStringList();
        if (sources.size() != 1) continue;
        // This card refers to the upstream drafter, not the target LLM.
        const auto source = sources.first().compare("RadixArk/Qwen4-35B-A3B-Dflash2",Qt::CaseInsensitive) == 0
            ? QString("Qwen/Qwen4-35B-A3B") : sources.first();
        if (!safeRepo(source) || source.section('/',-1).compare(name,Qt::CaseInsensitive)) continue;
        if (target.compare(source,Qt::CaseInsensitive) &&
            !(target.endsWith("-GGUF",Qt::CaseInsensitive) &&
              (target.startsWith("unsloth/",Qt::CaseInsensitive) || target.startsWith("bartowski/",Qt::CaseInsensitive) ||
               target.section('/',0,0).compare(source.section('/',0,0),Qt::CaseInsensitive) == 0))) continue;
        auto missing = parts;
        for (const auto &f : card.value("siblings").toList())
            missing.removeOne(f.toMap().value("rfilename").toString());
        if (!missing.isEmpty()) continue;
        if (!match.isEmpty()) return {};
        match = {{"repo",id},{"revision",card.value("sha")},{"target",source}};
    }
    return match;
}

void Library::refreshCatalog() {
    if (catalogStatus == "loading") return;
    const QUrl url(Registry::modelEndpoint + "api/models?author=incoai&search=DFlash2&full=true&cardData=true&limit=100");
    catalogStatus = "loading";
    emit draftsChanged();
    QNetworkRequest request(url);
    request.setTransferTimeout(18000);
    auto *reply = catalogNet.get(request);
    connect(reply,&QNetworkReply::downloadProgress,reply,[reply](qint64 n,qint64) {
        if (n > 16*1024*1024) reply->abort();
    });
    connect(reply,&QNetworkReply::finished,this,[this,reply] {
        reply->deleteLater();
        const auto doc = QJsonDocument::fromJson(reply->readAll());
        const bool ok = reply->error() == QNetworkReply::NoError && doc.isArray() && !doc.array().isEmpty();
        if (ok) catalog = doc.array().toVariantList();
        catalogStatus = ok ? "ready" : "error";
        emit draftsChanged();
    });
}

Map Library::draftMatches() const {
    Map result;
    if (catalog.isEmpty()) return result;
    const auto local = drafts();
    for (const auto &v : items) {
        const auto model = v.toMap();
        auto match = matchDraft(model,catalog);
        if (match.isEmpty()) continue;
        const auto folder = model.value("draft").toString();
        for (const auto &d : local) {
            const auto installed = d.toMap();
            if (installed.value("engine")!="splash" || !installed.value("ready").toBool() || installed.value("repo") != match.value("repo")) continue;
            if (installed.value("revision") == match.value("revision")) {
                match["local"] = installed.value("folder");
                if (installed.value("folder") == folder) match["current"] = true;
            }
        }
        result[idOf(model)] = match;
    }
    return result;
}

void Library::syncDraft(QString id, QString route) {
    if (waiting || transfer.busy()) return;
    const auto model = find(id);
    const auto match = matchDraft(model,catalog);
    if (catalogStatus != "ready" || match.isEmpty()) {
        emit message("暂未找到可确认的 DFlash2 版本");
        return;
    }
    const auto repo = match.value("repo").toString();
    get("/" + repo + "?blobs=true",[this,model,match,repo,route](QJsonDocument doc) {
        const auto package = draftPackage(doc.object().toVariantMap(),repo);
        if (package.isEmpty() || package.value("revision") != match.value("revision")) {
            refreshCatalog();
            emit message("仓库版本或文件清单已变化，已重新查询，请稍后重试");
            return;
        }
        resolveDraft(model,package,route);
    });
}

void Library::resolveDraft(Map model, Map package, QString route) {
    const auto id = idOf(model);
    if (id.isEmpty() || find(id) != model || transfer.busy() || waiting) return;
    const auto repo = package.value("repo");
    QString candidate;
    for (const auto &v : drafts()) {
        const auto item = v.toMap();
        if (item.value("engine")!="splash" || !item.value("ready").toBool() || item.value("repo") != repo) continue;
        if (item.value("revision") == package.value("revision")) {
            candidate = item.value("folder").toString();
            break;
        }
        if (item.value("revision").toString().isEmpty()) candidate = item.value("folder").toString();
    }
    if (candidate.isEmpty()) {
        startDraft(package,model,route);
        return;
    }
    checkFiles(candidate,package,[this,model,package,candidate,id,route](bool ok) {
        if (find(id) != model || transfer.busy() || waiting) return;
        if (!ok) {
            startDraft(package,model,route);
            return;
        }
        // Record the verified revision for legacy folders only after both hashes match.
        if (manifest(candidate).isEmpty() && validFolder(candidate)) {
            auto local = package;
            local["folder"] = candidate;
            List files;
            for (const auto &v : package.value("files").toList()) {
                auto f = v.toMap();
                f["path"] = candidate + "/" + f.value("path").toString().section('/',-1);
                files << f;
            }
            local["files"] = files;
            QFile out(modelsRoot() + "/" + candidate + "/studio-draft.json");
            if (out.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                const auto bytes = QJsonDocument::fromVariant(local).toJson();
                if (out.write(bytes) != bytes.size() || !out.flush()) out.remove();
                out.close();
                emit draftsChanged();
            }
        }
        if (candidate == model.value("draft")) {
            emit message("DFlash2 已是最新版本，文件校验通过");
            return;
        }
        bindDraft(id,candidate);
    });
}

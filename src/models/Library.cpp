#include "Library.h"
#include "DraftFiles.h"
#include "Removal.h"
#include "network/DownloadRoute.h"
#include "engine/Registry.h"
#ifdef Q_OS_WIN
#include "engine/LocalBackend.h"
#endif
#include <QtConcurrent>
#include <filesystem>
using namespace Data;
namespace {
const auto &mirror = Registry::modelEndpoint;
QString filePath(const Map &f) { return f.value("path").toString(); }
QString root() { return settings().value("models").toString(); }
using ModelRemoval::restricted;
QString initial(const Map &m) {
    for (auto f : m.value("files").toList())
        if (f.toMap().value("role") == "weight")
            return filePath(f.toMap());
    return {};
}
bool same(const Map &a, const Map &b) {
    return a.value("sha256") == b.value("sha256") &&
           a.value("size").toLongLong() == b.value("size").toLongLong();
}
// Preserve the previous revision without copying unchanged multi-GB shards.
// The installer always replaces files by rename, so links keep the old contents.
class ModelBackup {
    std::unique_ptr<QTemporaryDir> scratch;
    QString target, staged, prior;
    bool published = false;
  public:
    bool prepare(const Map &model, const QString &dir) {
        const auto id = idOf(model);
        const auto base = path("run/backups/models");
        if (!safe(id) || id.contains('/') || !under(home(), "run/backups/models/" + id) || !QDir().mkpath(base))
            return false;
        target = base + "/" + id;
        if (QFileInfo::exists(target) && idOf(read("run/backups/models/" + id + "/model.json")) != id)
            return false;
        scratch = std::make_unique<QTemporaryDir>(base + "/.stage-XXXXXX");
        if (!scratch->isValid())
            return false;
        staged = scratch->filePath("new");
        prior = scratch->filePath("old");
        for (const auto &v : model.value("files").toList()) {
            const auto rel = filePath(v.toMap());
            const QFileInfo src(dir + "/" + rel), dst(staged + "/" + rel);
            if (!under(dir, rel) || !src.isFile() || !QDir().mkpath(dst.absolutePath()))
                return false;
            std::error_code error;
            std::filesystem::create_hard_link(src.filesystemFilePath(), dst.filesystemFilePath(), error);
            if (error)
                return false;
        }
        return write(QDir(home()).relativeFilePath(staged + "/model.json"), model);
    }
    bool publish() {
        if (!scratch)
            return true;
        if (QFileInfo::exists(target) && !QDir().rename(target, prior))
            return false;
        published = QDir().rename(staged, target);
        return published;
    }
    void undo() {
        if (!scratch)
            return;
        if (published)
            QDir().rename(target, staged);
        if (QFileInfo::exists(prior) && !QDir().rename(prior, target))
            scratch->setAutoRemove(false);
    }
};
} // namespace
Library::Library(QObject *p, bool shared) : QObject(p), items(read("config/models.json")["models"].toList()), delegated(shared) {
#if defined(Q_OS_WIN) && !defined(STUDIO_HEADLESS)
    for (const auto &backend : LocalBackend::configured())
        if (!backend.entry.isEmpty() && find(idOf(backend.entry)).isEmpty())
            external << backend.entry;
#endif
    connect(this, &Library::changed, this, &Library::draftsChanged);
    connect(this, &Library::changed, this, &Library::refreshVariants);
    connect(&transfer, &Transfer::validated, this, [this](Map m, List files) { commit(transfer, m, files); });
    connect(&transfer, &Transfer::message, this, &Library::message);
    previous = read("cache/metadata/results.json");
    discovery.versions.configure([](const QJsonObject &obj) { return parse(obj.toVariantMap()); });
    discovery.loadPicks();
    connect(this, &Library::searchChanged, &discovery, &Discovery::syncResults);
    connect(&discovery, &Discovery::reset, this, [this] {
        searchTerm.clear();
        searchAuthor.clear();
        if (!waiting) note({});
        emit searchChanged();
        emit searchCompleted();
        emit cardProgress();
    });
    connect(&discovery, &Discovery::loaded, this, &Library::searchChanged);
    if (delegated) return;
    restoreDownloads();
    connect(&transfer, &Transfer::tasksChanged, this, &Library::saveDownloads);
}

// Store only the selected repository metadata. Never persist signed redirect URLs,
// absolute paths or connection details. Rebuild file names with the normal parser.
static Map downloadMetadata(const Map &model) {
    List siblings;
    for (const auto &entry : model.value("files").toList()) {
        const auto f = entry.toMap();
        siblings << Map{{"rfilename", filePath(f).section('/',2)}, {"size",f.value("size")},
                        {"lfs",Map{{"sha256",f.value("sha256")}}}, {"blobId",f.value("gitBlob")}};
    }
    return {{"id",model.value("repo")},{"sha",model.value("revision")},{"siblings",siblings},
            {"gguf",Map{{"context_length",model.value("contextLimit")}}},
            {"cardData",Map{{"base_model",model.value("baseModels")}}}};
}
static QString fingerprint(const Map &model) {
    return digest(QString::fromUtf8(QJsonDocument::fromVariant(model).toJson(QJsonDocument::Compact)));
}

static Map downloadRecord(const Map &model) {
    Map record{{"key",idOf(model)}};
    if (model.contains("downloadProxyOverride")) record["downloadProxyOverride"] = model.value("downloadProxyOverride");
    if (model.contains("draftPackage"))
        record["package"] = DraftFiles::metadata(model.value("draftPackage").toMap());
    if (model.value("componentOnly").toBool()) {
        if (model.contains("draftBase")) {
            record["draftBase"] = model.value("draftBase");
            record["draftChoice"] = model.value("draftChoice");
            record["draftUpdate"] = record.take("package");
        } else {
            record["componentOnly"] = true;
            record["target"] = idOf(model.value("bindTarget").toMap());
        }
    } else {
        record["model"] = downloadMetadata(model);
        record["draft"] = model.value("draft");
    }
    return record;
}
void Library::saveDownloads() {
    List pending;
    for (auto v : transfer.tasks()) {
        const auto &model = v.value<Transfer *>()->job;
        if (!model.value("componentOnly").toBool() && !idOf(model).startsWith("hf-") && find(idOf(model)).isEmpty()) continue;
        pending << downloadRecord(model);
    }
    if (!write("config/downloads.json", {{"pending",pending}}))
        emit message("未能保存下载清单，重启后请重新选择相同版本续传");
}
void Library::restoreDownloads() {
    restoring = true;
    const auto pending = read("config/downloads.json").value("pending").toList();
    for (const auto &entry : pending) enqueueRecord(entry.toMap());
    restoring = false;
}

// An IPC request carries the same repository metadata as a saved job. Derive
// URLs, files, and binding targets again using the writer's current catalog.
bool Library::enqueueRecord(const Map &record) {
    const auto key = record.value("key").toString();
    const auto installed = find(key);
    const auto route = DownloadRoute::resolve(record.value("downloadProxyOverride"));
    if (delegated || key.isEmpty() || route.isEmpty() || transfer.contains(key) ||
        (!restoring && record.value("base") != fingerprint(installed))) return false;
    if (record.contains("draftUpdate"))
        return enqueueDraftUpdate(key,record.value("draftUpdate").toMap(),record.value("draftBase").toString(),route,record.value("draftChoice").toMap());
    const auto metadata = record.value("package").toMap();
    if (record.value("componentOnly").toBool()) {
        const auto pkg = draftPackage(metadata,metadata.value("id").toString());
        const auto target = record.value("target").toString();
        if (pkg.isEmpty() || (!target.isEmpty() && (key!=target || installed.isEmpty())) ||
            (target.isEmpty() && key!="draft-"+digest(pkg.value("folder").toString())) ||
            (!restoring && restricted(key))) return false;
        startDraft(pkg,installed,route);
        return transfer.contains(key);
    }
    const auto parsed = parse(record.value("model").toMap());
    if (parsed.size()!=1) return false;
    auto model = parsed.first().toMap();
    const bool addingVision = !installed.isEmpty() && !installed.value("image").toBool() && model.value("image").toBool();
    if (!installed.isEmpty() && !addingVision) {
        const auto plan = modelUpdate(installed,parsed);
        if (plan.value("names").toStringList().isEmpty()) return false;
        model = plan.value("model").toMap();
    } else if (idOf(model)!=key) return false;
    if (addingVision) {
        if (model.value("repo")!=installed.value("repo")) return false;
        auto update = installed;
        update["image"] = true;
        update["files"] = model.value("files");
        update["revision"] = model.value("revision");
        update["bytes"] = model.value("bytes");
        model = update;
    }
    model["downloadProxyOverride"] = route;
    model.remove("projectors");
    if (model.value("family").toString().isEmpty())
        model["family"] = model.value("repo").toString().section('/',-1);
    const auto draft = installed.isEmpty() ? record.value("draft").toString() : installed.value("draft").toString();
    if (draft.isEmpty()) model.remove("draft");
    else if (draftReady(draft)) model["draft"] = draft;
    else {
        const auto pkg = draftPackage(metadata,metadata.value("id").toString(),draft);
        if (pkg.isEmpty() || !DraftFiles::validFolder(draft) || !QDir(root()+"/"+draft).isEmpty()) return false;
        model["draft"] = draft;
        model["draftPackage"] = pkg;
    }
    prepare(model, addingVision);
    return transfer.contains(key) || (installed.isEmpty() && !find(key).isEmpty());
}

void Library::refreshCatalogFromDisk() {
    const auto catalog = read("config/models.json");
    if (catalog.value("models").typeId()!=QMetaType::QVariantList && QFileInfo::exists(path("config/models.json"))) return;
    const auto next = catalog.value("models").toList();
    if (next == items) return;
    items = next;
    updates.clear();
    emit changed();
}
Map Library::find(const QString &id) const {
    for (auto m : models())
        if (idOf(m.toMap()) == id)
            return m.toMap();
    return {};
}
void Library::note(QString s, bool pending) {
    notice = s;
    waiting = pending;
    emit noticeChanged();
}
void Library::get(QString url, std::function<void(QJsonDocument)> done) {
    if (waiting) {
        emit message("请等待当前查询完成");
        return;
    }
    note(url.startsWith("?") ? "正在搜索模型…" : "正在读取版本与组件…", true);
    QNetworkRequest req{QUrl(mirror + "api/models" + url)};
    req.setTransferTimeout(18000);
    auto *r = net.get(req);
    connect(r, &QNetworkReply::downloadProgress, r, [r](qint64 n, qint64) {
        if (n > 32 * 1024 * 1024)
            r->abort();
    });
    connect(r, &QNetworkReply::finished, this, [this, r, done] {
        r->deleteLater();
        if (r->error() != QNetworkReply::NoError) {
            note("镜像访问失败 · " + r->errorString());
            emit message(notice);
            return;
        }
        auto d = QJsonDocument::fromJson(r->readAll());
        if (d.isNull()) {
            note("镜像返回的元数据无效");
            emit message(notice);
            return;
        }
        note("");
        done(d);
    });
}
void Library::restoreSearch() {
    if (waiting || !hasPrevious()) return;
    stopCards();
    discovery.leave();
    searchAuthor = previous.value("author").toString();
    searchTerm = previous.value("query").toString();
    hits = previous.value("results").toList();
    for (auto &entry : hits) {
        auto item = entry.toMap();
        if (!item.contains("marker")) {
            item["marker"] = ModelCards::marker(item.value("repo").toString(), {});
            entry = item;
        }
    }
    discovery.versions.prime(hits);
    note("上次检索的结果");
    emit searchChanged();
    emit searchCompleted();
}

void Library::cacheResults() {
    if (discovery.browsing()) return;
    previous = {{"results",hits},{"query",searchTerm},{"author",searchAuthor}};
    write("cache/metadata/results.json", previous);
}

void Library::stopCards() {
    discovery.cancelPaging();
    if (!checkingCards()) return;
    cards.stop();
    cacheResults();
    emit searchChanged();
    emit cardProgress();
}

void Library::checkCards(QString owner, bool retry) {
    if (waiting) return;
    cards.start(hits, owner, retry, [this] {
        if (!checkingCards()) cacheResults();
        emit searchChanged();
        emit cardProgress();
    });
    emit cardProgress();
}

void Library::search(QString query, QString author) {
    query = query.trimmed().left(180);
    author = author.trimmed();
    if (!author.isEmpty() && !QRegularExpression("^[a-zA-Z0-9_.-]{1,96}$").match(author).hasMatch()) {
        emit message("作者请填写仓库斜线前的用户名或组织名");
        return;
    }
    if (waiting) return;
    stopCards();
    discovery.leave();
    hits.clear();
    emit searchChanged();
    QString path = "?filter=gguf&limit=500&sort=downloads&direction=-1&expand[]=sha&expand[]=downloads&expand[]=tags";
    if (!query.isEmpty()) path += "&search=" + QString::fromLatin1(QUrl::toPercentEncoding(query));
    if (!author.isEmpty()) path += "&author=" + author;
    get(path, [this,query,author](auto d) {
        if (!d.isArray()) {
            note("镜像返回的仓库列表无效");
            return;
        }
        hits.clear();
        searchTerm = query;
        searchAuthor = author;
        for (auto v : d.array()) {
            auto o = v.toObject();
            auto id = o.value("id").toString();
            auto tags = o.value("tags").toVariant().toStringList();
            if (!safeRepo(id) || (!author.isEmpty() && id.section('/',0,0).compare(author,Qt::CaseInsensitive)) ||
                (!id.contains("gguf", Qt::CaseInsensitive) && !tags.contains("gguf",Qt::CaseInsensitive)))
                continue;
            Map item{{"repo", id}, {"downloads", o.value("downloads").toInteger()}, {"family", family(id)}};
            cards.annotate(item, o);
            hits << item;
        }
        discovery.versions.prime(hits);
        cacheResults();
        note(hits.isEmpty() ? QString("没有匹配的 GGUF 模型，请调整关键词或筛选条件") : QString("HF Mirror · %1 个 GGUF 仓库").arg(hits.size()));
        emit searchChanged();
        emit searchCompleted();
    });
}
// The repository and quantization alone cannot distinguish editions. Check
// every shard against the installation manifest without hashing GB on the UI thread.
void Library::refreshVariants() {
    if (options.isEmpty()) return;
    QHash<QString, Map> local;
    for (const auto &v : models()) {
        const auto m = v.toMap();
        if (const auto first = initial(m); !first.isEmpty()) local.insert(first, m);
    }
    const auto dir = root();
    for (auto &v : options) {
        auto m = v.toMap();
        m.remove("installed");
        m.remove("localStatus");
        m.remove("canAddVision");
        const auto model = local.value(initial(m));
        if (!model.isEmpty()) {
            QHash<QString, Map> shards;
            bool vision = false;
            for (const auto &part : model.value("files").toList()) {
                const auto f = part.toMap();
                if (f.value("role") == "weight") shards.insert(filePath(f), f);
                if (f.value("role") == "vision") vision = true;
            }
            bool matches = !shards.isEmpty() && shards.size() == m.value("parts").toInt();
            bool complete = true;
            for (const auto &part : m.value("files").toList()) {
                const auto f = part.toMap();
                if (f.value("role") != "weight") continue;
                const auto path = filePath(f);
                const auto saved = shards.value(path);
                matches &= same(f, saved);
                const QFileInfo file(dir + "/" + path);
                complete &= file.isFile() && file.size() == saved.value("size").toLongLong();
            }
            if (matches && complete) {
                m["installed"] = true;
                m["canAddVision"] = !vision && m.value("image").toBool() && idOf(m) == idOf(model)
                                    && !model.value("managedExternally").toBool();
            } else {
                m["localStatus"] = !complete ? "分片不完整" : "本地版本不同";
            }
        }
        v = m;
    }
    emit variantsChanged();
}

void Library::inspect(QString repo) {
    if (!safeRepo(repo) || waiting) return;
    if (!discovery.versions.contains(repo)) note("正在读取版本与组件…", true);
    discovery.versions.inspect(repo, [this, repo](List variants, QString error) {
        if (!error.isEmpty()) {
            note(error);
            emit message(error);
            return;
        }
        options = std::move(variants);
        if (options.isEmpty()) {
            emit variantsChanged();
            note("未找到带完整分片和 SHA-256 的 GGUF");
            emit message(notice);
            return;
        }
        note(repo);
        refreshVariants();
        emit showVariants();
    });
}
void Library::check(QString id) {
    const auto local = find(id);
    if (local.value("managedExternally").toBool())
        return;
    const QString repo = local.value("repo").toString();
    if (!safeRepo(repo))
        return;
    get("/" + repo + "?blobs=true", [this, id, local](auto d) {
        if (find(id) != local)
            return;
        if (d.object().value("id").toString() == local.value("repo").toString())
            discovery.versions.observe(local.value("repo").toString(), d.object().value("sha").toString());
        const auto plan = modelUpdate(local,parse(d.object().toVariantMap()));
        updates.remove(id);
        if (!plan.isEmpty()) emit modelChecked(id);
        if (plan.isEmpty())
            emit message("上游文件布局有变化或无法匹配，请重新选择版本");
        else if (!plan.value("names").toStringList().isEmpty()) {
            updates[id] = plan;
            emit message("发现可更新的分片");
        } else
            emit message("登记的文件哈希与 HF Mirror 一致");
        emit changed();
    });
}
void Library::verify(QString id) {
    if (waiting || transfer.busy())
        return;
    const auto model = find(id);
    if (model.value("managedExternally").toBool())
        return;
    auto files = model.value("files").toList();
    if (files.isEmpty())
        return;
    note("正在校验 SHA-256…", true);
    auto *w = new QFutureWatcher<QString>(this);
    connect(w, &QFutureWatcher<QString>::finished, this, [this, w] {
        QString err = w->result();
        w->deleteLater();
        note(err.isEmpty() ? "SHA-256 校验通过" : "校验失败 · " + err);
        emit message(notice);
    });
    w->setFuture(QtConcurrent::run([files, dir = root()]() -> QString {
        for (auto f : files) {
            auto m = f.toMap();
            QString rel = filePath(m);
            if (!under(dir, rel) || sha(dir + "/" + rel) != m["sha256"].toString())
                return rel.section('/', -1);
        }
        return {};
    }));
}
bool Library::registered(const QString &rel, QString except) const {
    for (auto v : items) {
        auto m = v.toMap();
        if (idOf(m) == except)
            continue;
        for (auto e : m["files"].toList())
            if (!filePath(e.toMap()).compare(rel, Qt::CaseInsensitive))
                return true;
    }
    return false;
}
qint64 Library::bytesToRemove(QString id) const {
    return ModelRemoval::preview(items,id).bytes;
}
bool Library::acquireWriter(QLockFile &writer) {
    if (!delegated) return true;
    writer.setStaleLockTime(0);
    if (!submitting() && writer.tryLock() && read("config/downloads.json").value("pending").toList().isEmpty())
        return true;
    emit message("模型库正忙，请先完成或取消下载");
    return false;
}
void Library::remove(QString id) {
    QLockFile writer(path("run/studio.lock"));
    if (!acquireWriter(writer)) return;
    if (transfer.busy() || waiting) {
        emit message(ModelRemoval::message(ModelRemoval::Error::Busy,true));
        return;
    }
    const auto plan = ModelRemoval::preview(items,id);
    QString retained;
    const auto error = ModelRemoval::apply(items,id,plan,retained);
    if (error!=ModelRemoval::Error::None) {
        emit message(ModelRemoval::message(error,true) + (retained.isEmpty() ? QString() : " · " + retained));
        return;
    }
    updates.remove(id);
    emit message(retained.isEmpty() ? "已移除模型，保留共享组件" : "已移除登记，文件留在 " + retained);
    emit changed();
}
// Reparse the file list at the IPC boundary. Never accept arbitrary URLs,
// paths, or a client-supplied destination for an installation.
bool Library::enqueueVerified(const Map &selected, const QVariant &proxy) {
    const auto rows = parse(downloadMetadata(selected));
    if (rows.size() != 1) return false;
    auto model = rows.first().toMap();
    const auto id = idOf(model);
    if (id != idOf(selected) || transfer.contains(id) || !find(id).isEmpty()) return false;
    model.remove("projectors");
    model.remove("draft");
    const auto route = DownloadRoute::resolve(proxy);
    if (route.isEmpty()) return false;
    model["downloadProxyOverride"] = route;
    if (model.value("family").toString().isEmpty())
        model["family"] = model.value("repo").toString().section('/', -1);
    prepare(model);
    return transfer.contains(id) || !find(id).isEmpty();
}

bool Library::enqueueUpdate(const Map &selected, const QString &base, const QVariant &proxy) {
    const auto id = idOf(selected);
    const auto local = find(id);
    const auto route = DownloadRoute::resolve(proxy);
    if (local.isEmpty() || transfer.contains(id) || route.isEmpty()) return false;
    // Rebuild trusted paths and URLs. Preserve local identity, settings and components.
    const auto plan = modelUpdate(local,parse(downloadMetadata(selected)));
    if (plan.value("base")!=base || plan.value("names").toStringList().isEmpty()) return false;
    auto updated = plan.value("model").toMap();
    updated["downloadProxyOverride"] = route;
    if (!updated.value("draft").toString().isEmpty() && !draftReady(updated.value("draft").toString())) {
        emit message("本地草稿模型不可用，请先检查已关联的组件");
        return false;
    }
    prepare(updated);
    return transfer.contains(id);
}

void Library::install(int index, bool vision, int projector, bool draft, QString route) {
    if (index < 0 || index >= options.size())
        return;
    auto m = options.at(index).toMap();
    const auto choices = m.take("projectors").toList();
    if (vision && (projector < 0 || projector >= choices.size()))
        return;
    auto local = find(idOf(m));
    if (m.value("installed").toBool() && m.value("canAddVision").toBool() && vision && !local.isEmpty()) {
        auto parts = local.value("files").toList();
        parts << choices.at(projector);
        local["files"] = parts;
        local["image"] = true;
        local["revision"] = m.value("revision");
        if (!route.isEmpty()) local["downloadProxyOverride"] = route;
        prepare(local, true);
        return;
    }
    if (m.contains("localStatus") || m.value("installed").toBool() || !local.isEmpty()) {
        emit message("该版本已登记，请在本地模型中检查更新");
        return;
    }
    List files;
    for (const auto &v : m.value("files").toList())
        if (v.toMap().value("role") == "weight")
            files << v;
    if (files.isEmpty())
        return;
    if (vision)
        files << choices.at(projector);
    m["files"] = files;
    m["image"] = vision;
    if (!draft)
        m.remove("draft");
    if (m.value("family").toString().isEmpty())
        m["family"] = m.value("repo").toString().section('/', -1);
    if (!route.isEmpty()) m["downloadProxyOverride"] = route;
    prepare(m);
}
void Library::update(QString id, QString route) {
    if (updates.contains(id) && !find(id).isEmpty()) {
        auto model = updates[id].toMap()["model"].toMap();
        if (!route.isEmpty()) model["downloadProxyOverride"] = route;
        prepare(model);
    }
}
void Library::prepare(Map m, bool visionOnly) {
    if (m.contains("downloadProxyOverride") && DownloadRoute::resolve(m["downloadProxyOverride"]).isEmpty()) {
        emit message("代理地址无效");
        return;
    }
    if (transfer.contains(idOf(m)) || waiting || (!restoring && (restricted(idOf(m)) || ModelRemoval::filesInUse(m)))) {
        emit message("请先结束当前任务或停止正在更新的模型");
        return;
    }
    List files;
    for (auto v : m["files"].toList()) {
        auto f = v.toMap();
        QString rel = filePath(f);
        if (!under(root(), rel)) {
            emit message("目标路径无效");
            return;
        }
        if (QFileInfo::exists(root() + "/" + rel)) {
            bool match = false;
            for (auto reg : items)
                for (auto e : reg.toMap()["files"].toList())
                    if (filePath(e.toMap()) == rel && same(f, e.toMap()) &&
                        QFileInfo(root() + "/" + rel).size() == f["size"].toLongLong())
                        match = true;
            if (match)
                continue;
            if (!registered(rel) || registered(rel, idOf(m))) {
                emit message("存在未登记或被共享的同名文件，已停止");
                return;
            }
        }
        if (visionOnly && f.value("role") != "vision") {
            emit message("本地权重已变化，请先在本地模型中检查更新");
            refreshVariants();
            return;
        }
        f["url"] = mirror + m["repo"].toString() + "/resolve/" + m["revision"].toString() + "/" +
                   rel.section('/', 2);
        files << f;
    }
    if (restoring || m.contains("draftPackage")) {
        enqueue(m, files + m.value("draftPackage").toMap().value("files").toList());
        return;
    }
#ifdef Q_OS_WIN
    if (!find(idOf(m)).contains("draft")) m.remove("draft");
    enqueue(m, files);
#else
    if (m.value("draft").toString().isEmpty())
        enqueue(m, files);
    else
        fetchDraft(m, files);
#endif
}
void Library::fetchDraft(Map m, List files) {
    const auto folder = m["draft"].toString();
    if (draftReady(folder)) {
        enqueue(m, files);
        return;
    }
    const auto repo = suggestedDraft(m["family"].toString());
    if (!safeRepo(repo)) {
        emit message("请在模型组件中指定草稿模型仓库");
        return;
    }
    get("/" + repo + "?blobs=true", [this, m, files, folder, repo](QJsonDocument d) mutable {
        const auto package = draftPackage(d.object().toVariantMap(), repo, folder);
        for (const auto &v : drafts()) {
            const auto local = v.toMap();
            if (local.value("engine")=="splash" && !package.isEmpty() && local.value("ready").toBool() && local.value("repo") == repo &&
                local.value("revision") == package.value("revision")) {
                m["draft"] = local.value("folder");
                enqueue(m, files);
                return;
            }
        }
        if (package.isEmpty() || !under(root(), folder) || QFileInfo::exists(root() + "/" + folder + "/config.json")
            || QFileInfo::exists(root() + "/" + folder + "/model.safetensors")) {
            emit message("草稿模型不完整，请检查组件或取消附带 DFlash2");
            return;
        }
        m["draftPackage"] = package;
        enqueue(m, files + package.value("files").toList());
    });
}
void Library::enqueue(Map model, List files) {
    // Temporary files are keyed by URL. Never let two writers own the same part.
    for (auto v : transfer.tasks()) {
        auto *other = v.value<Transfer *>();
        bool conflict = other->modelId() == idOf(model);
        for (const auto &part : other->parts)
            for (const auto &file : files)
                if (part.toMap().value("url") == file.toMap().value("url") ||
                    filePath(part.toMap()).compare(filePath(file.toMap()), Qt::CaseInsensitive) == 0)
                    conflict = true;
        if (conflict) {
            emit message("此模型或共享组件正在下载，请完成后再添加");
            return;
        }
    }
    if (delegated) {
        auto record = downloadRecord(model);
        record["base"] = fingerprint(find(idOf(model)));
        record["downloadProxyOverride"] = DownloadRoute::resolve(model.value("downloadProxyOverride"));
        emit queueRequested(record);
        return;
    }
    if (!transfer.busy()) {
        transfer.begin(model, files, restoring);
        return;
    }
    auto *task = new Transfer(&transfer);
    transfer.others << task;
    connect(task, &Transfer::message, this, &Library::message);
    connect(task, &Transfer::validated, this, [this, task](Map m, List parts) { commit(*task, m, parts); });
    connect(task, &Transfer::tasksChanged, this, [this, task] {
        if (!task->busy()) {
            transfer.others.removeOne(task);
            task->deleteLater();
        }
        emit transfer.tasksChanged();
    });
    task->begin(model, files, restoring);
}
void Library::commit(Transfer &task, Map m, List staged, int retries) {
    m.remove("downloadProxyOverride");
    Guard g;
    if (!g.locked && retries > 0) {
        // The macOS installer shares this lock. Keep verified files until it releases it.
        QTimer::singleShot(250, &task, [this, &task, m, staged, retries] {
            commit(task, m, staged, retries - 1);
        });
        return;
    }
    const auto id = idOf(m);
    const bool standalone = m.value("componentOnly").toBool();
    const auto package = m.take("draftPackage").toMap();
    const auto target = m.take("bindTarget").toMap();
    const bool reuse = standalone && m.value("reuseDraft").toBool();
    if (standalone && m.contains("draftBase")) {
        const auto plan = DraftFiles::updatePlan(target,DraftFiles::metadata(package),m.value("draftChoice").toMap());
        if (plan.value("base")!=m.value("draftBase")) {
            task.complete(false,"组件清单或关联已变化，请重新检查");
            return;
        }
    }
    if (reuse) {
        // Both files were verified where they are. Do not move or delete them.
        staged.clear();
    }
    // Compare the serialized catalog: QVariant nulls and numeric types may
    // change after JSON round-tripping an earlier commit in this same queue.
    if (!g.locked || QJsonDocument::fromVariant(read("config/models.json").value("models").toList()) !=
                     QJsonDocument::fromVariant(items) || ((!standalone || !target.isEmpty()) && restricted(id)) ||
        (!standalone && ModelRemoval::filesInUse(m)) ||
        (!target.isEmpty() && find(id) != target)) {
        task.complete(false, "模型正在使用，停止后重试");
        return;
    }
    auto next = items;
    const auto old = standalone ? Map{} : find(id);
    if (!old.isEmpty())
        next.removeAll(old);
    next << m;
    const auto dir = root();
    ModelBackup previous;
    if (!old.isEmpty() && !staged.isEmpty() && !previous.prepare(old, dir)) {
        task.complete(false, "无法备份上一版，请检查原文件和备份目录是否完整并支持同盘硬链接");
        return;
    }
    QStringList installed;
    QList<QPair<QString, QString>> backups;
    auto rollback = [&] {
        previous.undo();
        for (auto v : staged) {
            auto f = v.toMap();
            auto dest = dir + "/" + filePath(f);
            if (installed.contains(dest))
                QFile::rename(dest, f["tmp"].toString());
        }
        for (auto [p, b] : backups)
            QFile::rename(b, p);
        task.complete(false, "安装失败，请检查权限、文件冲突与磁盘空间");
    };
    for (auto v : staged) {
        auto f = v.toMap();
        auto rel = filePath(f);
        auto dest = dir + "/" + rel;
        if (!under(dir, rel) || !QDir().mkpath(QFileInfo(dest).absolutePath())) {
            rollback();
            return;
        }
        if (QFileInfo::exists(dest)) {
            QString b = dest + ".bak-" + QUuid::createUuid().toString(QUuid::Id128);
            if (!registered(rel) || registered(rel, id) || !QFile::rename(dest, b)) {
                rollback();
                return;
            }
            backups.append({dest, b});
        }
        if (!QFile::rename(f["tmp"].toString(), dest)) {
            rollback();
            return;
        }
        installed << dest;
    }
    QString manifest;
    if (!reuse && !package.isEmpty()) {
        const auto relative = package.value("folder").toString() + "/studio-draft.json";
        manifest = dir + "/" + relative;
        QFile out(manifest);
        const auto bytes = QJsonDocument::fromVariant(package).toJson();
        if (!under(dir, relative) || !out.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            rollback();
            return;
        }
        if (out.write(bytes) != bytes.size() || !out.flush()) {
            out.remove();
            rollback();
            return;
        }
        out.close();
    }
    if (standalone) {
        if (!target.isEmpty()) {
            auto linked = items;
            const auto index = linked.indexOf(target);
            auto model = target;
            DraftFiles::bindTo(model,package.value("engine","splash").toString(),package.value("folder").toString());
            if (index >= 0) linked[index] = model;
            if (index < 0 || !write("config/models.json",{{"models",linked}})) {
                if (!manifest.isEmpty()) QFile::remove(manifest);
                rollback();
                return;
            }
            items = linked;
            emit changed();
        }
        preview.clear();
        task.complete(true);
        emit draftsChanged();
        return;
    }
    auto prefs = settings();
    if (!previous.publish() || !write("config/profiles/" + id + ".json", profile(m)) ||
        !write("config/models.json", {{"models", next}})) {
        if (!manifest.isEmpty()) QFile::remove(manifest);
        rollback();
        return;
    }
    if (prefs["active"].toString().isEmpty()) {
        prefs["active"] = id;
        write("config/settings.json", prefs);
    }
    for (auto pair : backups)
        QFile::remove(pair.second);
    items = next;
    updates.remove(id);
    task.complete(true);
    emit changed();
}

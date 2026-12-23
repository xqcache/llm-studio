#include "Library.h"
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
bool restricted(const QString &id) {
    QLockFile active(path("run/model-"+digest(id)+".lock"));
    active.setStaleLockTime(0);
    if (QFileInfo::exists(path("run/model-"+digest(id)+".lock")) && !active.tryLock()) return true;
    for (const auto &tool : Registry::tools) {
        if (!QFileInfo::exists(path(tool.record())))
            continue;
        const auto running = read(tool.record()).value("key").toString();
        if (running.isEmpty() || running == id)
            return true;
    }
    return false;
}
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
Library::Library(QObject *p) : QObject(p), items(read("config/models.json")["models"].toList()) {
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
            {"cardData",Map{{"base_model",model.value("baseModels")}}}};
}
void Library::saveDownloads() {
    List pending;
    for (auto v : transfer.tasks()) {
        const auto &model = v.value<Transfer *>()->job;
        if (!idOf(model).startsWith("hf-") || model.value("componentOnly").toBool()) continue;
        Map record{{"model",downloadMetadata(model)},{"key",idOf(model)},{"draft",model.value("draft")}};
        if (model.contains("draftPackage"))
            record["package"] = downloadMetadata(model.value("draftPackage").toMap());
        if (model.contains("downloadProxyOverride")) record["downloadProxyOverride"] = model.value("downloadProxyOverride");
        pending << record;
    }
    if (!write("config/downloads.json", {{"pending",pending}}))
        emit message("未能保存下载清单，重启后请重新选择相同版本续传");
}
void Library::restoreDownloads() {
    restoring = true;
    const auto pending = read("config/downloads.json").value("pending").toList();
    for (const auto &entry : pending) {
        const auto record = entry.toMap();
        const auto parsed = parse(record.value("model").toMap());
        if (parsed.size() != 1) continue;
        auto model = parsed.first().toMap();
        if (idOf(model) != record.value("key").toString()) continue;
        if (record.contains("downloadProxyOverride")) model["downloadProxyOverride"] = record["downloadProxyOverride"];
        const auto installed = find(idOf(model));
        const bool addingVision = !installed.isEmpty() && !installed.value("image").toBool()
                                  && model.value("image").toBool();
        if (installed.value("revision") == model.value("revision") && !addingVision) continue;
        model.remove("projectors");
        if (model.value("family").toString().isEmpty())
            model["family"] = model.value("repo").toString().section('/',-1);
        const auto draft = record.value("draft").toString();
        if (draft.isEmpty()) model.remove("draft");
        else if (draftReady(draft)) model["draft"] = draft;
        else {
            const auto metadata = record.value("package").toMap();
            const auto pkg = draftPackage(metadata,metadata.value("id").toString(),draft);
            if (pkg.isEmpty() || !under(root(),draft) || QFileInfo::exists(root()+"/"+draft+"/studio-draft.json")) continue;
            model["draft"] = draft;
            model["draftPackage"] = pkg;
        }
        if (!installed.isEmpty()) {
            auto update = installed;
            if (addingVision) update["image"] = true;
            update["files"] = model.value("files");
            update["revision"] = model.value("revision");
            model = update;
        }
        prepare(model, addingVision);
    }
    restoring = false;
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
        const auto variants = parse(d.object().toVariantMap());
        updates.remove(id);
        for (auto v : variants) {
            const Map candidate = v.toMap();
            if (initial(candidate) != initial(local))
                continue;
            Map updated = local;
            List files;
            QStringList changedFiles;
            qint64 amount = 0;
            for (auto x : local.value("files").toList()) {
                auto old = x.toMap();
                bool matched = false;
                const auto available = old.value("role") == "vision" ? candidate.value("projectors").toList()
                                                                     : candidate.value("files").toList();
                for (auto y : available) {
                    auto cur = y.toMap();
                    if (filePath(old) != filePath(cur))
                        continue;
                    files << cur;
                    matched = true;
                    if (!same(cur, old) ||
                        QFileInfo(root() + "/" + filePath(cur)).size() != cur.value("size").toLongLong()) {
                        changedFiles << filePath(cur).section('/', -1);
                        amount += cur["size"].toLongLong();
                    }
                    break;
                }
                if (!matched) {
                    emit message("上游文件布局有变化，请重新选择版本");
                    emit changed();
                    return;
                }
            }
            if (!changedFiles.isEmpty()) {
                updated["files"] = files;
                updated["revision"] = candidate.value("revision");
                updates[id] = Map{{"model", updated}, {"size", amount}, {"names", changedFiles}};
                emit message("发现可更新的分片");
            } else
                emit message("登记的文件哈希与 HF Mirror 一致");
            emit changed();
            return;
        }
        emit changed();
        emit message("上游没有找到完全匹配的分片组");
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
    qint64 n = 0;
    auto m = find(id);
    for (auto v : m["files"].toList())
        if (!registered(filePath(v.toMap()), id))
            n += v.toMap()["size"].toLongLong();
    return n;
}
void Library::remove(QString id) {
    Guard g;
    const Map m = find(id);
    if (!g.locked || restricted(id) || transfer.busy() || waiting || m.isEmpty() ||
        m.value("managedExternally").toBool()) {
        emit message("模型正在使用或注册表忙，未删除");
        return;
    }
    const QString repo = m.value("repo").toString();
    QStringList paths;
    for (auto v : m.value("files").toList()) {
        QString rel = filePath(v.toMap());
        if (!safeRepo(repo) || !rel.startsWith(repo + "/") || !rel.endsWith(".gguf", Qt::CaseInsensitive) ||
            !under(root(), rel)) {
            emit message("文件路径不安全，已取消删除");
            return;
        }
        if (!registered(rel, id) && QFileInfo::exists(root() + "/" + rel))
            paths << root() + "/" + rel;
    }
    auto next = items;
    next.removeAll(m);
    auto prefs = settings();
    auto previous = prefs;
    if (prefs["active"] == id)
        prefs["active"] = next.isEmpty() ? QString() : idOf(next.first().toMap());
    // Stage renames next to the originals, then move the batch to Finder Trash.
    const QString bin = root() + "/.ModelIsle-" + QUuid::createUuid().toString(QUuid::Id128);
    if (!QDir().mkdir(bin)) {
        emit message("无法创建删除暂存目录");
        return;
    }
    QList<QPair<QString, QString>> moved;
    auto undo = [&] {
        for (auto [p, b] : moved)
            QFile::rename(b, p);
        QDir().rmdir(bin);
        emit message("删除未完成，保留模型登记");
    };
    for (const QString &p : paths) {
        const QString b = bin + "/" + QFileInfo(p).fileName();
        if (!QFile::rename(p, b)) {
            undo();
            return;
        }
        moved.append({p, b});
    }
    if (!write("config/settings.json", prefs)) {
        undo();
        return;
    }
    if (!write("config/models.json", {{"models", next}})) {
        write("config/settings.json", previous);
        undo();
        return;
    }
    items = next;
    updates.remove(id);
    if (!QFile::moveToTrash(bin))
        emit message("已移除登记，文件留在 " + bin);
    else
        emit message("模型已移到废纸篓，保留共享组件");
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
    if (transfer.contains(idOf(m)) || waiting || (!restoring && restricted(idOf(m)))) {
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
    if (restoring) {
        enqueue(m, files + m.value("draftPackage").toMap().value("files").toList());
        return;
    }
#ifdef Q_OS_WIN
    m.remove("draft");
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
            if (!package.isEmpty() && local.value("ready").toBool() && local.value("repo") == repo &&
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
    if (!g.locked || ((!standalone || !target.isEmpty()) && restricted(id)) ||
        (!target.isEmpty() && (find(id) != target || read("config/models.json").value("models").toList() != items))) {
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
    if (!package.isEmpty()) {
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
            model["draft"] = package.value("folder");
            if (index >= 0) linked[index] = model;
            if (index < 0 || !write("config/models.json",{{"models",linked}})) {
                QFile::remove(manifest);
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

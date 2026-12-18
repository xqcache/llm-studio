#include "Library.h"
#include "engine/Registry.h"
#include <QtConcurrent>

using namespace Data;
namespace {
const QString prefix = "_shared/DFlash2/";
const QStringList parts{"config.json", "model.safetensors"};
QString modelsRoot() { return settings().value("models").toString(); }
bool validFolder(const QString &folder) {
    if (!folder.startsWith(prefix) || folder.count('/') != 2 || !under(modelsRoot(), folder))
        return false;
    for (const auto &name : parts + QStringList{"studio-draft.json"})
        if (!under(modelsRoot(), folder + "/" + name))
            return false;
    return true;
}
Map manifest(const QString &folder) {
    if (!validFolder(folder)) return {};
    QFile file(modelsRoot() + "/" + folder + "/studio-draft.json");
    if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024) return {};
    auto data = QJsonDocument::fromJson(file.readAll()).object().toVariantMap();
    return data.value("folder") == folder ? data : Map{};
}
bool hexHash(const QString &value, int size) {
    static const QRegularExpression hex("^[a-f0-9]+$");
    return value.size() == size && hex.match(value).hasMatch();
}
QStringList references(const List &models, const QString &folder) {
    QStringList names;
    for (const auto &v : models) {
        const auto m = v.toMap();
        if (!m.value("draft").toString().compare(folder, Qt::CaseInsensitive))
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
    for (const auto &name : parts) {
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
        for (const auto &name : parts) bytes += QFileInfo(root + "/" + folder + "/" + name).size();
        if (!bytes && info.isEmpty() && references(items, folder).isEmpty()) continue;
        result << Map{{"folder",folder},{"name",info.value("repo",dir)},{"repo",info.value("repo",suggestedDraft(dir))},
                      {"revision",info.value("revision","")},{"ready",draftReady(folder)},{"bytes",bytes},
                      {"references",references(items,folder)}};
    }
    return result;
}

Map Library::draftPackage(const Map &meta, const QString &repo, QString folder) {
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
        const auto size = f.value("size").toLongLong();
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
            if (item.value("repo") == repo && item.value("revision") == preview.value("revision") &&
                item.value("ready").toBool()) preview["installed"] = true;
        }
        emit draftsChanged();
    });
}

void Library::installDraft() {
    if (waiting || transfer.busy() || preview.isEmpty() || preview.value("installed").toBool()) return;
    const auto folder = preview.value("folder").toString();
    const QDir target(modelsRoot() + "/" + folder);
    if (!validFolder(folder) || (target.exists() &&
        !target.isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))) {
        emit message("目标组件目录已存在或路径无效，请先检查本地文件");
        return;
    }
    transfer.begin({{"id","draft-" + digest(folder)},{"repo",preview.value("repo")},{"quant","DFlash2"},
                    {"componentOnly",true},{"draftPackage",preview}},preview.value("files").toList());
}

void Library::bindDraft(QString id, QString folder) {
    Guard guard;
    auto next = items;
    if (!guard.locked || waiting || transfer.busy() || read("config/models.json").value("models").toList() != items ||
        (!folder.isEmpty() && !draftReady(folder))) {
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
        if (folder.isEmpty()) m.remove("draft");
        else m["draft"] = folder;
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
    Guard guard;
    if (!guard.locked || waiting || transfer.busy() || !validFolder(folder) ||
        read("config/models.json").value("models").toList() != items || !references(items,folder).isEmpty()) {
        emit message("请先解除全部关联并结束当前任务");
        return;
    }
    QDir directory(modelsRoot() + "/" + folder);
    const auto entries = directory.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const auto &name : entries)
        if ((!parts.contains(name) && name != "studio-draft.json") || !QFileInfo(directory.filePath(name)).isFile()) {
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
    const auto dir = modelsRoot() + "/" + folder + "/";
    note("正在校验 DFlash2…",true);
    auto *watcher = new QFutureWatcher<bool>(this);
    connect(watcher,&QFutureWatcher<bool>::finished,this,[this,watcher] {
        const auto ok = watcher->result();
        watcher->deleteLater();
        note("");
        emit message(ok ? "DFlash2 两个文件校验通过" : "组件与校验清单不一致，请检查版本或重新下载");
    });
    watcher->setFuture(QtConcurrent::run([dir,package] {
        auto missing = parts;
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

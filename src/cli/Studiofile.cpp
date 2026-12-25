#include "Client.h"
#include "ModelNames.h"
#include "models/DraftFiles.h"

namespace Cli {
namespace {
constexpr int manifestLimit = 4 * 1024 * 1024;

[[noreturn]] void invalid() {
    fail(1,tr("Invalid Studiofile or incomplete model. Check revision, shards and component hashes.",
              "清单无效或模型不完整，请检查固定版本、分片和组件哈希。"));
}

void requirePath(const QString &root, const QString &rel) {
    static const QRegularExpression reserved(
        R"((?:^|/)(?:con|prn|aux|nul|com[1-9]|lpt[1-9])(?:[./]|$))",
        QRegularExpression::CaseInsensitiveOption);
    if (!under(root,rel) || rel.contains('\n') || reserved.match(rel).hasMatch())
        fail(1,tr("Unsafe path or symbolic link","路径不安全或包含符号链接"));
}

void writeNew(const QString &file, const Map &map) {
    const auto bytes = QJsonDocument::fromVariant(map).toJson();
    QFile out(file);
    if (bytes.size()>manifestLimit || !out.open(QIODevice::WriteOnly | QIODevice::NewOnly)
        || out.write(bytes)!=bytes.size() || !out.flush())
        fail(1,tr("Cannot write manifest","无法写入清单"));
}

// Hash exactly the bytes being copied. Never buffer a model or reopen it after verification.
void transfer(const QString &source, const Map &file, const QString &destination = {}) {
    const auto rel = file.value("path").toString();
    const auto size = file.value("size").toLongLong();
    requirePath(source,rel);
    QFile in(source+"/"+rel), out(destination+"/"+rel);
    if (!QFileInfo(in).isFile() || !in.open(QIODevice::ReadOnly) || in.size()!=size)
        fail(1,tr("Missing file or size mismatch: ","文件缺失或大小不符：")+rel);
    if (!destination.isEmpty()) {
        requirePath(destination,rel);
        if (!QDir().mkpath(QFileInfo(out).absolutePath()) || !out.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            fail(1,tr("Cannot create file: ","无法创建文件：")+rel);
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer(1024*1024,Qt::Uninitialized);
    qint64 total = 0;
    while (total<size) {
        auto n = in.read(buffer.data(),qMin<qint64>(buffer.size(),size-total));
        if (n<=0 || (out.isOpen() && out.write(buffer.constData(),n)!=n))
            fail(1,tr("Copy or read failed: ","复制或读取失败：")+rel);
        hash.addData(QByteArrayView(buffer.constData(),n));
        total += n;
    }
    if (in.size()!=size || (out.isOpen() && !out.flush()) ||
        QString::fromLatin1(hash.result().toHex())!=file.value("sha256").toString())
        fail(1,tr("SHA-256 or write check failed: ","SHA-256 或写入校验失败：")+rel);
    if (file.contains("gitBlob")) {
        // Only small draft configs may have a Git blob ID instead of an LFS digest.
        if (!in.seek(0)) invalid();
        auto blob = "blob " + QByteArray::number(size) + '\0' + in.read(size);
        if (QString::fromLatin1(QCryptographicHash::hash(blob,QCryptographicHash::Sha1).toHex())
            !=file.value("gitBlob").toString()) invalid();
    }
}

struct Bundle {
    Map spec, model, draft;
    List files;
    qint64 bytes = 0;
};

// Recreate catalog entries through the same adapters as a network install.
// Never accept an ID, launch options, URL or absolute destination from a bundle.
Bundle describe(const Map &input, const Map &draft, bool exporting) {
    Bundle b;
    QSet<QString> paths;
    auto component = [&](const Map &entry, bool isDraft) {
        const auto repo = entry.value("repo").toString();
        const auto rev = entry.value("revision").toString();
        const auto folder = isDraft ? entry.value("folder").toString() : repo;
        if (!safeRepo(repo) || !DraftFiles::hexHash(rev,40) ||
            (isDraft && !DraftFiles::validFolder(folder))) invalid();
        List siblings, files;
        for (const auto &v : entry.value("files").toList()) {
            const auto f = v.toMap();
            const auto rel = f.value("path").toString();
            const auto size = f.value("size").toLongLong();
            if (!safe(rel) || !rel.startsWith(folder+"/") || paths.contains(rel.toLower()) ||
                size<=0 || size>(1LL<<40) || paths.size()>=8192) invalid();
            paths.insert(rel.toLower());
            const auto name = rel.mid(folder.size()+1);
            auto hash = f.value("sha256").toString();
            auto role = f.value("role").toString();
            if (isDraft) role = name=="config.json" ? "draft-config" : "draft-weight";
            Map file{{"role",role},{"path",rel},{"size",size}};
            Map sibling{{"rfilename",name},{"size",size}};
            const auto git = f.value("gitBlob").toString();
            if (isDraft && !git.isEmpty()) {
                if (name!="config.json" || size>1024*1024 || !DraftFiles::hexHash(git,40)) invalid();
                if (exporting && hash.isEmpty()) {
                    requirePath(home(),"models/"+rel);
                    if (!QFileInfo(path("models/"+rel)).isFile()) invalid();
                    hash = sha(path("models/"+rel));
                }
                file["gitBlob"] = git;
                sibling["blobId"] = git;
            } else sibling["lfs"] = Map{{"sha256",hash}};
            if (!DraftFiles::hexHash(hash,64)) invalid();
            file["sha256"] = hash;
            siblings << sibling;
            files << file;
            b.files << file;
            b.bytes += size;
        }
        Map metadata{{"id",repo},{"sha",rev},{"siblings",siblings}};
        Map spec{{"repo",repo},{"revision",rev},{"files",files}};
        if (isDraft) {
            b.draft = DraftFiles::package(metadata,repo,folder);
            if (b.draft.isEmpty() || files.size()!=DraftFiles::parts.size()) invalid();
            b.model["draft"] = folder;
            spec["folder"] = folder;
        } else {
            const auto variants = parse(metadata);
            if (variants.size()!=1) invalid();
            b.model = variants.first().toMap();
            b.model.remove("draft");
            b.model.remove("projectors");
            if (b.model.value("family").toString().isEmpty()) b.model["family"] = repo.section('/',-1);
            if (b.model.value("files").toList()!=files || b.model.value("quant")!=entry.value("quant")
                || (entry.contains("parts") && entry.value("parts")!=b.model.value("parts"))) invalid();
            spec["quant"] = b.model.value("quant");
        }
        return spec;
    };
    b.spec = component(input,false);
    b.spec["format"] = "modelisle/v1";
    if (!draft.isEmpty()) b.spec["draft"] = component(draft,true);
    return b;
}

Bundle load(const QString &dir) {
    requirePath(dir,"Studiofile");
    QFile file(dir+"/Studiofile");
    if (!QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly) || file.size()>manifestLimit) invalid();
    const auto doc = QJsonDocument::fromJson(file.read(manifestLimit+1));
    if (!doc.isObject()) invalid();
    const auto spec = doc.object().toVariantMap();
    auto b = describe(spec,spec.value("draft").toMap(),false);
    if (doc!=QJsonDocument::fromVariant(b.spec)) invalid();
    return b;
}

void report(const Bundle &b, const QString &dir, QString action, QString title) {
    const auto id = idOf(b.model);
    const auto file = dir+"/Studiofile";
    const auto rev = b.spec.value("revision").toString();
    print({{"action",action},{"id",id},{"revision",rev},{"manifest",file},
           {"files",b.files},{"bytes",b.bytes},{"repo",b.spec.value("repo")},{"quant",b.spec.value("quant")}},
          title+" · "+id+" · "+rev.left(12)+" · "+QLocale().formattedDataSize(b.bytes)+"\n"+file);
}

QString directory(const QStringList &args) {
    if (args.size()!=1 || args.first().isEmpty() || args.first().startsWith('-'))
        fail(2,tr("Expected a bundle directory","请指定离线包目录"));
    return QDir(args.first()).absolutePath();
}

void exportBundle(QStringList args) {
    const auto manifestOnly = args.removeOne("--manifest-only");
    QString quant;
    const auto index = args.indexOf("--quant");
    if (index>=0) {
        args.removeAt(index);
        quant = args.value(index);
        if (quant.isEmpty() || quant.startsWith('-')) fail(2,"--quant Q");
        args.removeAt(index);
    }
    const auto selector = takeSelector(args);
    const auto dir = directory(args);
    const auto m = ModelNames().resolve(models(),selector,quant);
    const auto folder = m.value("draft").toString();
    Map draft;
    if (!folder.isEmpty()) {
        draft = DraftFiles::manifest(folder);
        if (draft.isEmpty()) fail(1,tr("Missing draft manifest","缺少草稿模型清单"));
    }
    auto b = describe(m,draft,true);
    const QFileInfo target(dir);
    if (target.exists() || target.isSymLink()) fail(3,tr("Output already exists","导出目录已存在"));
    requirePath(home(),"models");
    QTemporaryDir stage(target.absolutePath()+"/.modelisle-export-XXXXXX");
    if (!stage.isValid()) fail(1,tr("Cannot create bundle. Check the parent directory.",
                                    "无法创建离线包，请检查上级目录。"));
    for (const auto &v : b.files)
        transfer(path("models"),v.toMap(),manifestOnly ? QString() : stage.filePath("models"));
    writeNew(stage.filePath("Studiofile"),b.spec);
    if (!QDir().rename(stage.path(),dir)) fail(1,tr("Cannot publish bundle","无法保存离线包"));
    stage.setAutoRemove(false);
    report(b,dir,manifestOnly?"locked":"exported",manifestOnly?tr("Locked","清单已生成"):tr("Exported","已导出"));
}

void checkTarget(const Bundle &b, bool checkHashes) {
    for (auto file : {"models","config/models.json","config/downloads.json","run/studio.lock","run/studio-windows"})
        requirePath(home(),QDir(home()).relativeFilePath(path(file)));
    for (const auto &v : models()) {
        const auto m = v.toMap();
        if (idOf(m)==idOf(b.model) || m.value("alias")==b.model.value("alias"))
            fail(3,tr("Model already registered","模型已登记"));
    }
    if (!readConfig("config/downloads.json").value("pending").toList().isEmpty())
        fail(3,tr("Downloads pending","尚有下载任务"));
    for (const auto &v : b.files) {
        const auto f = v.toMap();
        const auto rel = "models/"+f.value("path").toString();
        requirePath(home(),rel);
        if (QFileInfo::exists(path(rel))) {
            // Shared files are reused only after checking their contents.
            if (!QFileInfo(path(rel)).isFile() || QFileInfo(path(rel)).size()!=f.value("size").toLongLong()
                || (checkHashes && sha(path(rel))!=f.value("sha256").toString()))
                fail(3,tr("Conflicting file: ","文件冲突：")+rel);
        }
    }
    if (!b.draft.isEmpty()) {
        const auto folder = b.draft.value("folder").toString();
        const auto rel = "models/"+folder+"/studio-draft.json";
        requirePath(home(),rel);
        if (QFileInfo::exists(path(rel))) {
            const auto saved = DraftFiles::manifest(folder);
            if (saved.value("repo")!=b.draft.value("repo") || saved.value("revision")!=b.draft.value("revision")
                || saved.value("files")!=b.draft.value("files"))
                fail(3,tr("Conflicting draft manifest","草稿模型清单冲突"));
        }
    }
}

void install(const Bundle &b, const QString &source) {
    if (!QDir().mkpath(path("models")) || !QDir().mkpath(path("config/profiles")) ||
        !QDir().mkpath(path("run/studio-windows"))) fail(1,tr("Cannot create workspace","无法创建工作目录"));
    QTemporaryDir stage(path("models/.modelisle-import-XXXXXX"));
    if (!stage.isValid()) fail(1,tr("Cannot stage import","无法创建导入临时目录"));
    QStringList pending;
    for (const auto &v : b.files) {
        const auto f = v.toMap();
        const auto rel = f.value("path").toString();
        if (QFileInfo::exists(path("models/"+rel))) {
            transfer(source,f);
        } else {
            transfer(source,f,stage.path());
            pending << rel;
        }
    }
    if (!b.draft.isEmpty()) {
        const auto rel = b.draft.value("folder").toString()+"/studio-draft.json";
        if (!QDir().mkpath(QFileInfo(stage.filePath(rel)).absolutePath())) invalid();
        writeNew(stage.filePath(rel),b.draft);
        pending << rel;
    }
    // Only publish verified files. Recheck conflicts after staging, under both library locks.
    QLockFile writer(path("run/studio.lock"));
    writer.setStaleLockTime(0);
    if (!writer.tryLock()) fail(3,tr("Workspace busy","工作目录正忙"));
    Guard guard;
    if (!guard.locked) fail(3,tr("Model library busy","模型库正忙"));
    checkTarget(b,true);
    auto catalog = readConfig("config/models.json");
    auto entries = catalog.value("models").toList();
    entries << b.model;
    catalog["models"] = entries;
    QStringList added;
    auto rollback = qScopeGuard([&]{ for (const auto &file : added) QFile::remove(file); });
    for (const auto &rel : pending) {
        const auto dest = path("models/"+rel);
        if (QFileInfo::exists(dest)) continue;
        if (!QDir().mkpath(QFileInfo(dest).absolutePath()) || !QFile::rename(stage.filePath(rel),dest))
            fail(1,tr("Cannot install file: ","无法安装文件：")+rel);
        added << dest;
    }
    for (const auto &v : b.files)
        if (!QFileInfo(path("models/"+v.toMap().value("path").toString())).isFile()) invalid();
    if (!write("config/models.json",catalog)) fail(1,tr("Cannot save model index","无法保存模型索引"));
    rollback.dismiss();
}

} // namespace

void studiofile(QStringList args) {
    if (args.isEmpty()) fail(2,"studiofile COMMAND");
    const auto action = args.takeFirst();
    if (action=="export") return exportBundle(args);
    const bool importing = action=="import";
    if (!importing && action!="verify") fail(2,tr("Unknown command","未知子命令"));
    const bool dry = importing && args.removeOne("--dry-run");
    const bool yes = importing && args.removeOne("--yes");
    const bool local = !importing && args.removeOne("--local");
    const auto dir = directory(args);
    const auto b = load(dir);
    requirePath(local?home():dir,"models");
    const auto source = local ? path("models") : dir+"/models";
    if (importing) checkTarget(b,dry);
    if (!importing || dry) {
        for (const auto &v : b.files) transfer(source,v.toMap());
        return report(b,dir,dry?"planned":"verified",dry?tr("Ready to import","可导入"):tr("Verified","校验通过"));
    }
    if (!yes) confirm(tr("Import ","导入 ")+b.spec.value("repo").toString()+" · "+b.spec.value("quant").toString()
                      +" · "+QLocale().formattedDataSize(b.bytes)+"\n"+path("models"));
    install(b,source);
    report(b,dir,"imported",tr("Imported","已导入"));
}
} // namespace Cli

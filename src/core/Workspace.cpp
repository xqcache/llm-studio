#include "Workspace.h"
#include <QtSql>
#include <filesystem>

namespace Data {
namespace {
void require(bool ok, const QString &message) {
    if (!ok) throw message;
}
bool inside(const QString &base, const QString &file) {
    const auto rel = QDir(base).relativeFilePath(file);
    return !QDir::isAbsolutePath(rel) && rel != ".." && !rel.startsWith("../");
}
void checkDatabase(const QString &file) {
    if (!QFileInfo::exists(file)) return;
    const auto name = QUuid::createUuid().toString();
    bool ok = false;
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE",name);
        db.setConnectOptions("QSQLITE_OPEN_READONLY");
        db.setDatabaseName(file);
        if (db.open()) {
            QSqlQuery q("PRAGMA integrity_check",db);
            ok = q.next() && q.value(0).toString()=="ok";
        }
    }
    QSqlDatabase::removeDatabase(name);
    require(ok, "历史数据库校验失败");
}
void relocateSettings(const QString &file, const QString &from, const QString &to) {
    QFile input(file);
    if (!input.exists()) return;
    require(input.open(QIODevice::ReadOnly),"无法读取配置");
    const auto doc = QJsonDocument::fromJson(input.readAll());
    input.close();
    require(doc.isObject(),"配置格式错误，请检查 settings.json");
    auto obj = doc.object();
    for (const auto &key : {"models","cache"}) {
        const auto value = obj.value(key).toString();
        if (QDir::isAbsolutePath(value) && inside(from,value))
            obj[key] = QDir(to).filePath(QDir(from).relativeFilePath(value));
    }
    if (obj == doc.object()) return;
    QSaveFile out(file);
    const auto bytes = QJsonDocument(obj).toJson();
    require(out.open(QIODevice::WriteOnly) && out.write(bytes)==bytes.size() && out.commit(),"无法更新目录配置");
}
}

WorkspaceMove::WorkspaceMove(const QString &folder)
    : source(QDir(home()).canonicalPath()), target(QDir(folder).canonicalPath()) {}

QMap<QString,QString> WorkspaceMove::inventory(const QString &base) const {
    QMap<QString,QString> result;
    for (const auto &root : roots) {
        auto collect = [&](const QFileInfo &f) {
            const auto rel = QDir(base).relativeFilePath(f.filePath());
            require(!f.isJunction(),"不支持目录联接："+rel);
            if (f.isSymLink()) {
                require(!f.canonicalFilePath().isEmpty() && inside(base+"/"+root,f.canonicalFilePath()),"不支持外部链接："+rel);
                result[rel] = "L"+QDir(base).relativeFilePath(f.canonicalFilePath());
            } else if (f.isDir()) {
                require(f.isReadable(),"无法读取目录："+rel);
                result[rel] = "D";
            } else {
                require(f.isFile() && f.isReadable(),"无法读取文件："+rel);
                result[rel] = QString("F%1:%2").arg(f.size()).arg(f.lastModified().toMSecsSinceEpoch());
            }
        };
        const auto dir = base+"/"+root;
        require(!QFileInfo(dir).isSymLink() && QFileInfo(dir).isDir(),"目录无效："+dir);
        collect(QFileInfo(dir));
        QDirIterator it(dir,QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System,QDirIterator::Subdirectories);
        while (it.hasNext()) collect(it.nextFileInfo());
    }
    return result;
}

QString WorkspaceMove::copy(QPromise<QString> &progress) {
    try {
        require(!source.isEmpty() && !QDir(source).isRoot() && QFileInfo(source)!=QFileInfo(QDir::homePath()) && !target.isEmpty() && !inside(source,target) && !inside(target,source),
                "请在原工作目录之外选择独立的空文件夹");
        auto existing = QDir(target).entryList(QDir::AllEntries|QDir::Hidden|QDir::System|QDir::NoDotAndDotDot);
        existing.removeAll(".DS_Store");
        require(existing.isEmpty(),
                "迁移目标必须为空，已有数据请使用“只切换”");
        guard = std::make_unique<Guard>();
        require(guard->locked,"工作目录正忙");
        require(!QFileInfo::exists(source+"/run/splash.pid") && !QFileInfo::exists(source+"/run/llama.pid")
                && QDir(source+"/run/studio-windows").entryList({"atomic.lock","strata.lock","llama.lock"}).isEmpty(),"请先停止所有推理服务");
        require(!QFileInfo::exists(source+"/data/studio.db-wal") && !QFileInfo::exists(source+"/data/studio.db-journal"),
                "数据库仍在使用，请稍后重试");
        for (const auto &name : {"config","data","models","cache","engines","outputs","runtimes",
                                 "run/logs","run/energy","run/usage","run/backups"}) {
            const QFileInfo info(source+"/"+name);
            if (info.exists() || info.isSymLink()) roots << name;
        }
        require(!QFileInfo(source+"/run").isSymLink() && !QFileInfo(source+"/run").isJunction(),"运行目录不可为链接");
        original = inventory(source);
        qint64 size = 0, done = 0;
        for (auto i = original.cbegin(); i != original.cend(); ++i)
            if (i.value().startsWith('F')) size += QFileInfo(source+"/"+i.key()).size();
        const auto available = QStorageInfo(target).bytesAvailable();
        require(available < 0 || available >= size,"空间不足，需要 "+QLocale().formattedDataSize(size));
        QTemporaryDir stage(target+"/.studio-XXXXXX");
        require(stage.isValid(),"无法写入目标目录");
        progress.setProgressRange(0,100);
        QByteArray block(4*1024*1024,Qt::Uninitialized);
        for (auto i = original.cbegin(); i != original.cend(); ++i) {
            require(!progress.isCanceled(),"已取消迁移");
            const auto from = source+"/"+i.key(), dest = stage.filePath(i.key());
            if (i.value()=="D") {
                require(QDir().mkpath(dest),"无法创建目录："+i.key());
            } else if (i.value().startsWith('L')) {
                const auto link = QDir(QFileInfo(dest).absolutePath()).relativeFilePath(stage.filePath(i.value().mid(1)));
                std::error_code error;
                std::filesystem::create_symlink(QFileInfo(link).filesystemFilePath(),QFileInfo(dest).filesystemFilePath(),error);
                require(!error,"无法保留符号链接："+i.key());
            } else {
                QFile input(from), output(dest);
                require(input.open(QIODevice::ReadOnly) && output.open(QIODevice::NewOnly|QIODevice::WriteOnly),
                        "无法复制："+i.key());
                auto digest = [&](QFile &file, bool writing) {
                    QCryptographicHash hash(QCryptographicHash::Sha256);
                    while (true) {
                        require(!progress.isCanceled(),"已取消迁移");
                        auto n = file.read(block.data(),block.size());
                        require(n >= 0,"读取失败："+i.key());
                        if (!n) break;
                        if (writing) require(output.write(block.constData(),n)==n,"写入失败："+i.key());
                        hash.addData(QByteArrayView(block.constData(),n));
                        done += n;
                        progress.setProgressValue(int(95.*done/(2.*qMax<qint64>(size,1))));
                    }
                    return hash.result();
                };
                const auto hash = digest(input,true);
                require(output.flush() && input.size()==output.size(),"文件不完整："+i.key());
                output.close();
#ifdef Q_OS_UNIX
                require(output.setPermissions(input.permissions() & (QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner|
                        QFileDevice::ReadGroup|QFileDevice::WriteGroup|QFileDevice::ExeGroup|
                        QFileDevice::ReadOther|QFileDevice::WriteOther|QFileDevice::ExeOther)),"无法保留文件权限："+i.key());
#endif
                require(output.open(QIODevice::ReadOnly) && hash==digest(output,false),"文件校验失败："+i.key());
            }
        }
        for (const auto &file : {"config/settings.json","config/windows/settings.json"})
            relocateSettings(stage.filePath(file),home(),target);
        checkDatabase(stage.filePath("data/studio.db"));
        require(!progress.isCanceled() && inventory(source)==original,"已取消或源文件发生变化");
        require(QDir().mkdir(target+"/run"),"目标目录已变化");
        destinationLock = std::make_unique<QLockFile>(target+"/run/studio.lock");
        require(destinationLock->tryLock(),"新目录正在使用");
        QStringList moved;
        try {
            for (const auto &root : roots) {
                require(QDir().rename(stage.filePath(root),target+"/"+root),"无法写入："+root);
                moved.prepend(root);
            }
            published = inventory(target);
            require(saveHome(target),"工作目录设置保存失败");
        } catch (...) {
            for (const auto &root : moved) QDir().rename(target+"/"+root,stage.filePath(root));
            destinationLock.reset();
            QDir().rmdir(target+"/run");
            throw;
        }
        completed = true;
        progress.setProgressValue(100);
        return {};
    } catch (const QString &error) {
        return error;
    }
}

QString WorkspaceMove::trashOriginals() {
    try {
        require(completed && savedHome()==target && inventory(target)==published && inventory(source)==original,
                "目录内容已变化，保留原文件");
        for (const auto &root : roots)
            require(!inside(source+"/"+root,QCoreApplication::applicationFilePath()),"应用位于旧目录内，保留原文件");
        for (const auto &root : roots) {
            const auto folder = source+"/"+root;
            require(QFile::moveToTrash(folder),
                    "无法移到废纸篓，已保留未清理的文件："+folder);
        }
        return {};
    } catch (const QString &error) {
        return error;
    }
}
}

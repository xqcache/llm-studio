#include "Removal.h"
#include "engine/Registry.h"
#include <utility>

namespace ModelRemoval {
using namespace Data;

QString message(Error error, bool chinese) {
    switch (error) {
    case Error::External:
        return chinese ? "外部管理的模型不能删除" : "Cannot remove an externally managed model";
    case Error::InUse:
        return chinese ? "模型正在使用，请先停止对应实例" : "Stop the instance using this model first";
    case Error::Busy:
        return chinese ? "模型库忙，请等待下载或其他操作完成" : "Model library busy. Finish pending operations first";
    case Error::Changed:
        return chinese ? "模型清单已变化，请重新检查" : "Model list changed. Review the selection again";
    case Error::Invalid:
        return chinese ? "模型登记或文件路径不安全，已取消删除" : "Invalid model record or unsafe file path";
    case Error::Write:
        return chinese ? "移除失败，请检查文件和目录权限" : "Removal failed. Check file and directory permissions";
    case Error::None:
        return {};
    }
    return {};
}

QString fileLeaseKey(const QString &absolutePath) {
    return "file:" + QFileInfo(absolutePath).canonicalFilePath().toCaseFolded();
}

static bool leased(const QString &key) {
    const auto file = path("run/model-" + digest(key) + ".lock");
    if (!QFileInfo::exists(file)) return false;
    QLockFile active(file);
    active.setStaleLockTime(0);
    return !active.tryLock();
}

bool restricted(const QString &id) {
    if (leased(id)) return true;
    for (const auto &tool : Registry::tools) {
        if (!QFileInfo::exists(path(tool.record()))) continue;
        const auto running = read(tool.record()).value("key").toString();
        if (running.isEmpty() || running == id) return true;
    }
    return false;
}

bool filesInUse(const Map &model) {
    for (const auto &entry : model.value("files").toList()) {
        const auto rel = entry.toMap().value("path").toString();
        if (!under(path("models"),rel)) return true;
        const auto file = path("models/"+rel);
        if (QFileInfo::exists(file) && leased(fileLeaseKey(file))) return true;
    }
    return false;
}

Plan preview(const List &items, const QString &id) {
    const auto invalid = [] { return Plan{{},{},0,Error::Invalid}; };
    if (id.isEmpty() || !under(home(),"models")) return invalid();
    Map selected;
    QSet<QString> otherFiles;
    for (const auto &row : items) {
        const auto model = row.toMap();
        if (idOf(model) == id) {
            if (!selected.isEmpty()) return invalid();
            selected = model;
        } else {
            for (const auto &v : model["files"].toList())
                otherFiles.insert(v.toMap()["path"].toString().toCaseFolded());
        }
    }
    if (selected.value("managedExternally").toBool()) return {{},{},0,Error::External};
    const auto repo = selected["repo"].toString();
    const auto files = selected["files"].toList();
    if (!safeRepo(repo) || files.isEmpty()) return invalid();
    if (restricted(id)) return {{},{},0,Error::InUse};
    Plan plan;
    const auto root = path("models");
    for (const auto &v : files) {
        const auto rel = v.toMap()["path"].toString();
        if (!rel.startsWith(repo + "/") || !rel.endsWith(".gguf", Qt::CaseInsensitive) ||
            !under(root,rel)) return invalid();
        if (otherFiles.contains(rel.toCaseFolded())) {
            plan.shared << rel;
            continue;
        }
        const QFileInfo file(root + "/" + rel);
        if (!file.exists()) continue;
        if (!file.isFile() || plan.files.contains(rel)) return invalid();
        if (leased(fileLeaseKey(file.absoluteFilePath()))) return {{},{},0,Error::InUse};
        plan.files << rel;
        plan.bytes += file.size();
    }
    return plan;
}

Error apply(List &items, const QString &id, const Plan &plan, QString &retained) {
    if (plan.error != Error::None) return plan.error;
    Guard guard;
    if (!guard.locked) return Error::Busy;
    auto index = read("config/models.json");
    if (index.value("models").toList()!=items) return Error::Changed;
    const auto checked = preview(items,id);
    if (checked.error!=Error::None) return checked.error;
    if (checked!=plan) return Error::Changed;
    auto next = items;
    next.removeIf([&](const QVariant &v) { return idOf(v.toMap())==id; });
    index["models"] = next;
    const auto previous = read("config/settings.json");
    const bool changeActive = previous.value("active")==id;
    auto prefs = previous;
    if (changeActive) prefs["active"] = next.isEmpty() ? QString() : idOf(next.first().toMap());

    // Keep a reversible staging area on the same filesystem until both writes succeed.
    const auto root = path("models");
    const auto bin = root + "/ModelIsle-" + QUuid::createUuid().toString(QUuid::Id128);
    if (!plan.files.isEmpty() && !QDir().mkdir(bin)) return Error::Write;
    QList<QPair<QString,QString>> moved;
    auto undo = [&] {
        for (const auto &pair : std::as_const(moved))
            if (!QFile::rename(pair.second,pair.first)) retained = bin;
        if (!plan.files.isEmpty()) QDir().rmdir(bin);
        return Error::Write;
    };
    for (const auto &rel : plan.files) {
        const auto file = root + "/" + rel;
        const auto name = QFileInfo(file).fileName();
        auto staged = bin + "/" + name;
        if (QFileInfo::exists(staged))
            staged = bin + "/" + QString::number(moved.size()) + "-" + name;
        if (!QFile::rename(file,staged)) return undo();
        moved.append({file,staged});
    }
    if (changeActive && !write("config/settings.json",prefs)) return undo();
    if (!write("config/models.json",index)) {
        if (changeActive) write("config/settings.json",previous);
        return undo();
    }
    items = next;
    if (!moved.isEmpty() && !QFile::moveToTrash(bin)) retained = bin;
    return Error::None;
}
}

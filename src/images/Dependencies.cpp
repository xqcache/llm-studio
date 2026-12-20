#include "Pictures.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QCryptographicHash>

using namespace Data;

namespace {
bool verified(const Map &entry) {
    static const QRegularExpression hash("^[a-f0-9]{64}$");
    return entry.value("size").toLongLong() > 0 && hash.match(entry.value("sha256").toString()).hasMatch();
}

// Never reuse an existing multi-GB weight on the strength of its filename alone.
List checkLocal(List parts, List files, const QString &root) {
    for (auto &value : parts) {
        auto part = value.toMap();
        const auto entry = part.value("entry").toMap();
        if (entry.isEmpty()) continue;
        const auto rel = entry.value("rel").toString();
        const auto name = QFileInfo(rel).fileName();
        auto candidates = files;
        candidates.removeAll(rel);
        candidates.prepend(rel);
        for (const auto &v : candidates) {
            const auto local = v.toString();
            if (local.section('/',-1).compare(name,Qt::CaseInsensitive) || !under(root,local)) continue;
            QFile file(root + "/" + local);
            if (!QFileInfo(file).isFile()) continue;
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (file.size() == entry.value("size").toLongLong() && file.open(QIODevice::ReadOnly) &&
                hash.addData(&file) && hash.result().toHex() == entry.value("sha256").toByteArray()) {
                part["local"] = local;
                break;
            }
            if (local == rel) {
                part["invalid"] = rel;
                part["error"] = "本地同名文件校验失败";
                part.remove("entry");
                break;
            }
        }
        value = part;
    }
    return parts;
}
}

void Pictures::cancelDependencies() {
    ++dependencyRevision;
    dependencyFiles.clear();
    checkedParts.clear();
    dependencyWeight.clear();
}

int Pictures::prepareDependencies(Map weight) {
    cancelDependencies();
    if (blocked() || !candidates.contains(weight)) return 0;
    const auto name = weight.value("file").toString();
    const auto repo = weight.value("repo").toString();
    static const QRegularExpression skip(
        R"((^|[/_. -])(lora|adapter|controlnet|vae|ae|clip|text_encoders?(_2)?|tokenizer|transformer|mmproj)([/_. -]|$))",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression model(R"(\.(gguf|safetensors|sft)$)",QRegularExpression::CaseInsensitiveOption);
    if (!model.match(name).hasMatch() || skip.match(repo.section('/',-1) + "/" + name).hasMatch()) return 0;
    const auto rules = componentRules(repo + "/" + name);
    auto parts = componentSources(rules.value("kind").toString());
    if (parts.isEmpty()) return 0;
    for (auto &v : parts) {
        auto part = v.toMap();
        const auto role = part.value("role").toString();
        const QRegularExpression pattern(rules.value(role).toString(),QRegularExpression::CaseInsensitiveOption);
        if (pattern.match(name.section('/',-1)).hasMatch()) return 0;
        List matches;
        for (const auto &item : candidates) {
            const auto entry = item.toMap();
            const auto file = entry.value("file").toString();
            if (verified(entry) && model.match(file).hasMatch() &&
                pattern.match(file.section('/',-1)).hasMatch() &&
                !file.contains("lora", Qt::CaseInsensitive) && !file.contains("-of-") &&
                !file.contains("mmproj",Qt::CaseInsensitive)) matches << item;
        }
        if (matches.size() == 1) part["entry"] = matches.first();
        v = part;
    }
    dependencyWeight = weight.value("rel").toString();
    const int revision = dependencyRevision;
    // Even a fully cached plan must wait until the picker has saved its request id.
    QTimer::singleShot(0, this, [this,revision,parts] { resolveDependencies(revision,parts,false); });
    return revision;
}

void Pictures::resolveDependencies(int revision, List parts, bool editor) {
    if (revision != dependencyRevision) return;
    QSet<QString> repos;
    for (const auto &v : parts) {
        const auto part = v.toMap();
        if (!part.contains("entry") && !part.contains("error")) repos.insert(part["repo"].toString());
    }
    if (!repos.isEmpty()) {
        auto pending = std::make_shared<int>(repos.size());
        auto result = std::make_shared<List>(parts);
        for (const auto &repo : repos) {
            discovery.versions.inspect(repo,[this,revision,editor,repo,pending,result](List rows, QString error) {
                if (revision != dependencyRevision) return;
                for (auto &v : *result) {
                    auto part = v.toMap();
                    if (part["repo"] != repo || part.contains("entry")) continue;
                    for (auto row : rows) {
                        auto e = row.toMap();
                        if (e["repo"] == repo && e["file"] == part["file"] && verified(e)) {
                            part["entry"] = row;
                            break;
                        }
                    }
                    if (!part.contains("entry")) part["error"] = error.isEmpty() ? "未找到可校验版本" : error;
                    v = part;
                }
                if (!--*pending) resolveDependencies(revision,*result,editor);
            });
        }
        return;
    }

    auto *watch = new QFutureWatcher<List>(this);
    connect(watch,&QFutureWatcherBase::finished,this,[this,revision,editor,watch] {
        watch->deleteLater();
        if (revision != dependencyRevision) return;
        const auto rows = watch->result();
        List downloads;
        QStringList details;
        qint64 bytes = 0;
        for (const auto &v : rows) {
            const auto part = v.toMap();
            const auto entry = part["entry"].toMap();
            const bool reuse = part.contains("local");
            if (part.contains("invalid")) invalidComponents.insert(part["invalid"].toString());
            if (reuse) invalidComponents.remove(part["local"].toString());
            if (!entry.isEmpty() && !reuse) {
                downloads << entry;
                bytes += entry["size"].toLongLong();
            }
            if (!editor) continue;
            if (entry.isEmpty()) {
                emit message(part["title"].toString() + " · " + part["error"].toString());
                return;
            }
            details << part["title"].toString() + " · " + entry["repo"].toString() + "\n" +
                       entry["file"].toString() + " · " + (reuse ? QString("复用本地") :
                       QLocale().formattedDataSize(entry["size"].toLongLong()));
        }
        dependencyFiles = downloads;
        checkedParts = rows;
        if (!editor) emit dependenciesReady(revision,rows);
        else if (downloads.isEmpty()) {
            scan();
            configureDownloaded({}, dependencyWeight, rows);
            emit message("组件已在本地，校验通过");
        } else {
            details << "合计下载 " + QLocale().formattedDataSize(bytes);
            emit plan(downloads, details.join("\n"));
        }
    });
    watch->setFuture(QtConcurrent::run(checkLocal,parts,files,home()));
}

#include "MatchInternal.h"
#include "images/Pictures.h"

using namespace Data;
using namespace MatchDetail;
Map Match::picture(const Device &d, const List &entries) {
    if (entries.isEmpty() || d.ram <= 0) return unavailable("缺少文件或内存信息，请手动选择");
    const auto repo = entries.first().toMap().value("repo").toString();
    if (attachment(repo.section('/', -1))) return unavailable("这是组件仓库，请手动选择配套主模型");
    static const QRegularExpression weight(R"(\.(gguf|safetensors|sft|npz)$)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression shard(R"(^(.+)-(\d{5})-of-(\d{5})(\.[^.]+)$)");
    QMap<QString, List> groups;
    QMap<QString, int> counts;
    QSet<QString> folders;
    const auto repoRules = Pictures::componentRules(repo);
    const auto componentPattern = [&](QString key) {
        const auto pattern = repoRules.value(key).toString();
        return QRegularExpression(pattern.isEmpty() ? "(?!)" : pattern, QRegularExpression::CaseInsensitiveOption);
    };
    const auto encoder = componentPattern("encoder"), vae = componentPattern("vae");
    QMap<QString, List> components;
    QMap<QString, QSet<int>> directoryParts;
    QMap<QString, int> directoryCounts;
    bool incomplete = false, over = false;
    for (const auto &v : entries) {
        const auto m = v.toMap();
        const auto name = m.value("file").toString();
        const auto folder = name.section('/',0,0);
        if (folder == "tokenizer" && name.contains('/')) folders.insert(folder);
        if (!weight.match(name).hasMatch()) continue;
        const auto split = shard.match(name);
        const QString key = split.hasMatch() ? split.captured(1) + split.captured(4) : name;
        if (name.contains('/')) {
            folders.insert(folder);
            if (split.hasMatch()) {
                const int index = split.captured(2).toInt(), total = split.captured(3).toInt();
                if (index < 1 || index > total || directoryCounts.value(key, total) != total ||
                    directoryParts[key].contains(index)) incomplete = true;
                directoryParts[key].insert(index);
                directoryCounts[key] = total;
            }
        }
        if (folder == "transformer" || name.endsWith(".npz", Qt::CaseInsensitive)) continue;
        const auto base = name.section('/', -1);
        const QString role = encoder.match(base).hasMatch() ? "encoder" : vae.match(base).hasMatch() ? "vae" : "";
        if (!role.isEmpty()) {
            if (!split.hasMatch() && !name.contains("lora", Qt::CaseInsensitive)) components[role] << m;
            continue;
        }
        if (attachment(name)) continue;
        groups[key] << m;
        counts[key] = split.hasMatch() ? split.captured(3).toInt() : 1;
    }
    Map best;
    int high = -1;
    const auto consider = [&](const QString &label, List files, bool directory) {
        const auto rules = repoRules.isEmpty() ? Pictures::componentRules(repo + "/" + label) : repoRules;
        const int mainCount = files.size();
        QStringList missing;
        double reserve = 0;
        if (!directory) {
            for (const auto &source : Pictures::componentSources(rules.value("kind").toString())) {
                const auto role = source.toMap().value("role").toString();
                const auto options = components.value(role);
                if (options.size() == 1) files << options.first();
                else {
                    missing << (QString(role) == "vae" ? "VAE" : "编码器");
                    reserve += source.toMap().value("gib").toDouble();
                }
            }
        }
        double size = reserve;
        for (const auto &v : files) size += v.toMap()["size"].toDouble() / GiB;
        int score = fit(d, size, label);
        if (score < 0) { over = true; return; }
        if (!rules.isEmpty()) score += 15;
        if (!missing.isEmpty()) score -= 12;
        if (score <= high) return;
        high = score;
        QString why = estimate(d, size);
        if (rules.isEmpty()) why += " · 架构未知，请核对组件";
        else if (!missing.isEmpty()) why += " · 含" + missing.join("、") + "预估";
        best = {{"ok",true},{"score",score},{"repo",repo},{"files",files},{"label",label},
                {"mainCount",mainCount},{"directory",directory},{"reason",why},{"sizeGiB",size}};
    };
    for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
        const auto &files = it.value();
        QSet<int> parts;
        for (const auto &v : files) {
            const auto split = shard.match(v.toMap()["file"].toString());
            if (split.hasMatch() && split.captured(3).toInt() == files.size() &&
                split.captured(2).toInt() > 0 && split.captured(2).toInt() <= files.size())
                parts.insert(split.captured(2).toInt());
        }
        if (files.size() != counts[it.key()] || (counts[it.key()] > 1 && parts.size() != files.size())) {
            incomplete = true;
            continue;
        }
        consider(it.key(), files, false);
    }
    for (auto it = directoryCounts.cbegin(); it != directoryCounts.cend(); ++it)
        if (directoryParts[it.key()].size() != it.value()) incomplete = true;
    if (!incomplete && groups.isEmpty() && d.directories && folders.contains("transformer") && folders.contains("text_encoder")
        && folders.contains("tokenizer") && folders.contains("vae") &&
        repoRules.value("directory").toBool() && !repoRules.value("encoder").toString().isEmpty())
        consider("完整目录", entries, true);
    if (!best.isEmpty()) return best;
    return unavailable(over ? "权重和组件预计超出内存预算" : incomplete ? "主模型分片不完整，请核对文件" :
                       "未找到匹配的主模型或目录工具，请手动核对格式");
}

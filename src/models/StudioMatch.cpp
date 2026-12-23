#include "MatchInternal.h"
#include "engine/Studio.h"
#include <cmath>

using namespace Data;
using namespace MatchDetail;
using Match::deviceFor;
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

namespace {
Match::Device hardware(const Map &resources, const Pictures &pictures, bool picture) {
    auto d = deviceFor(resources);
    if (picture)
        for (const auto &engine : pictures.engines())
            d.directories |= engine.toMap().value("directory").toBool();
    return d;
}
}

Map Studio::matchVersions(bool picture, const List &entries) const {
    const auto d = hardware(resources, images, picture);
    if (picture) return Match::picture(d, entries);
    auto result = Match::language(d, entries);
    if (!result["ok"].toBool()) return result;
    const auto entry = entries.at(result["index"].toInt()).toMap();
    const auto draft = entry["draft"].toString();
    if (!draft.isEmpty()) {
        for (const auto &item : library->drafts()) {
            const auto cached = item.toMap();
            if (cached["folder"] == draft && cached["ready"].toBool() &&
                cached["bytes"].toDouble() / GiB + result["sizeGiB"].toDouble() <= d.budget())
                result["draft"] = true;
        }
    }
    return result;
}

Map Studio::matchCatalog(bool picture, const List &repos) {
    const auto d = hardware(resources, images, picture);
    auto *feed = static_cast<Discovery *>(picture ? images.feed() : library->feed());
    QSet<QString> seen;
    Map best;
    int high = -1, checked = 0;
    for (const auto &v : repos) {
        const auto row = v.toMap();
        const auto repo = row.value("repo").toString();
        if (seen.contains(repo) || !safeRepo(repo)) continue;
        seen.insert(repo);
        const auto files = feed->versions.cached(repo);
        if (files.isEmpty()) continue;
        ++checked;
        auto suggestion = picture ? Match::picture(d, files) : Match::language(d, files);
        if (!suggestion.value("ok").toBool()) continue;
        // Prefer a balanced model size for the device over a tiny high-precision file.
        const double gb = suggestion["sizeGiB"].toDouble();
        const int score = suggestion["score"].toInt() + (row.contains("use") ? 12 : 0) -
                          qRound(40 * std::abs(gb / d.budget() - .65));
        if (score > high) {
            high = score;
            best = suggestion;
        }
    }
    if (best.isEmpty()) best = unavailable(checked ? "已读取的仓库中没有符合内存和文件条件的版本" :
                                           "版本信息尚未就绪，请稍后再试或手动选择版本");
    best["checked"] = checked;
    return best;
}

Map Studio::matchTool(bool picture, const List &tools) const {
    const auto d = deviceFor(resources);
    if (!picture) {
        const auto required = requiredTool(current).value("id").toString();
        if (!required.isEmpty() && !hasVision(current))
            return unavailable("当前模型缺少必需的视觉投影，请先补齐组件");
        auto model = current;
        const auto draft = model.take("draft").toString();
        if (!draft.isEmpty()) {
            for (const auto &v : library->drafts()) {
                const auto package = v.toMap();
                if (package["folder"] == draft && package["ready"].toBool()) {
                    model["draft"] = draft;
                    model["draftGiB"] = package["bytes"].toDouble() / GiB;
                }
            }
        }
        return Match::tool(d, tools, model, required, config.value("engine").toString(),
                           !required.isEmpty() || (hasVision(current) && config.value("vision",true).toBool()));
    }
    const auto model = images.selectedProfile();
    if (!model.isEmpty()) {
        const auto error = images.validate(model);
        if (!error.isEmpty()) return unavailable(error);
    }
    const auto file = model.value("model").toString();
    const bool folder = !file.isEmpty() && QFileInfo(QDir(home()).absoluteFilePath(file)).isDir();
    int high = -1;
    Map best;
    for (int i = 0; i < tools.size(); ++i) {
        const auto t = tools.at(i).toMap();
        if (t.value("directory").toBool() != folder) continue;
        bool supported = model.isEmpty();
        for (const auto &kind : t.value("kinds").toList())
            supported |= idOf(kind.toMap()) == model.value("kind").toString();
        if (!supported) continue;
        int score = (t.value("installed").toBool() ? 5 : 0) + (idOf(t) == model.value("engine") ? 10 : 0);
        if (score <= high) continue;
        high = score;
        const int side = (d.gpu > 0 ? d.gpu : d.ram * .6) >= 12 ? 1024 : 768;
        best = {{"ok",true},{"row",i},{"id",idOf(t)},{"name",t.value("name")},{"installed",t.value("installed")},
                {"profile",idOf(model)},{"side",side},{"reason",model.isEmpty() ? "尚未选择模型，优先支持单文件权重" :
                 folder ? "当前模型为完整目录" : "当前配置使用单文件或分体权重"}};
    }
    return best.isEmpty() ? unavailable("当前生图配置没有匹配的工具，请核对模型格式") : best;
}

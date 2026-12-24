#include "MatchInternal.h"
#include "engine/Studio.h"
#include <cmath>

using namespace Data;
using namespace MatchDetail;
using Match::deviceFor;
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

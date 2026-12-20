#include "Match.h"
#include "engine/Studio.h"
#ifdef Q_OS_MACOS
#include <sys/sysctl.h>
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#endif
#include <cmath>

using namespace Data;
namespace {
constexpr double GiB = 1073741824.;
Match::Device deviceFor(const Map &resources) {
    Match::Device d;
#ifdef Q_OS_MACOS
    quint64 total = 0;
    size_t length = sizeof(total);
    if (!sysctlbyname("hw.memsize", &total, &length, nullptr, 0)) d.ram = total / GiB;
    d.unified = true;
#elif defined(Q_OS_WIN)
    MEMORYSTATUSEX mem{sizeof(MEMORYSTATUSEX)};
    if (GlobalMemoryStatusEx(&mem)) d.ram = mem.ullTotalPhys / GiB;
    d.gpu = resources.value("gpuTotal").toDouble() / GiB;
    d.cuda = resources.value("cudaDriver").toInt();
#endif
    Q_UNUSED(resources);
    return d;
}

Map unavailable(QString why) { return {{"ok", false}, {"reason", why}}; }
bool attachment(const QString &path) {
    static const QRegularExpression part(
        R"((^|[/_. -])(lora[s]?|lycoris|adapter|controlnet|mmproj|imatrix|draft|dflash2?|mtp|projector|vae|tokenizer|text[-_ ]?encoders?(_\d+)?|clip(_[lg])?|ae|t5xxl|encoder|embedding[s]?)([/_. -]|$))",
        QRegularExpression::CaseInsensitiveOption);
    return part.match(path).hasMatch();
}

// Prefer 6–8 bit variants with headroom. Very low-bit and unrecognized
// encodings are fallbacks, and fit is always checked using real file sizes.
int precision(const QString &text) {
    static const QRegularExpression quant(R"((?:^|[._/ -])I?Q([2-8])(?:[._/ -]|$))",
                                          QRegularExpression::CaseInsensitiveOption);
    const int bits = quant.match(text).captured(1).toInt();
    if (bits) return bits * 5;
    if (text.contains("F16", Qt::CaseInsensitive)) return 39;
    if (text.contains("FP4", Qt::CaseInsensitive)) return 20;
    return 15;
}

int fit(const Match::Device &d, double size, const QString &label) {
    if (size <= 0 || size > d.budget()) return -1;
    const bool offload = !d.unified && d.gpu > 0 && size > d.gpu * .82;
    return 100 + precision(label) - qRound(18 * size / d.budget()) - (offload ? 35 : 0);
}

QString estimate(const Match::Device &d, double size) {
    QString text = QString("约 %1 GiB · 预算 %2 GiB").arg(size, 0, 'f', 1).arg(d.budget(), 0, 'f', 1);
    if (d.gpu > 0 && size > d.gpu * .82) text += " · 可能需要 CPU 分担";
    return text;
}

// Estimate context conservatively when actual KV dimensions are unavailable.
QString context(const Match::Device &d, const Map &model, double size) {
    double headroom = d.budget() + 1. - size;
    if (!d.unified && d.gpu > 0 && d.cuda > 0)
        headroom = qMin(headroom, d.gpu - qMin(size, d.gpu * .82) - 1.);
    int k = headroom >= 9 ? 32 : headroom >= 5 ? 16 : headroom >= 2 ? 8 : 4;
    if (isXiaomiOcr(model)) k = qMin(k, 8);
    const int limit = model.value("contextLimit").toInt();
    if (limit > 0 && limit < 1024) return {};
    const int cap = limit / 1024;
    if (cap > 0) k = qMin(k, cap);
    return QString::number(k) + "K";
}

bool hasVision(const Map &m) {
    for (const auto &v : m.value("files").toList())
        if (v.toMap().value("role") == "vision") return true;
    return false;
}
} // namespace

double Match::Device::budget() const {
    return qMax(0., ram - qMax(3., ram * .20) - 2.);
}

Map Match::language(const Device &d, const List &variants) {
    if (d.ram <= 0) return unavailable("无法读取本机内存，请手动选择");
    Map best;
    int high = -1;
    bool over = false, missing = false;
    for (int i = 0; i < variants.size(); ++i) {
        const auto m = variants[i].toMap();
        const auto label = m.value("quant").toString();
        const auto files = m.value("files").toList();
        const auto repo = m.value("repo").toString();
        // Mixed repositories often advertise MTP or IMATRIX in the title.
        // Keep excluding auxiliary files by their own names below.
        static const QRegularExpression edition(R"((^|[-_. ])(?:mtp|imatrix)(?=$|[-_. ]))",
                                                QRegularExpression::CaseInsensitiveOption);
        auto title = repo.section('/', -1);
        if (!parameterScale(title).isEmpty()) title.remove(edition);
        if (files.isEmpty() || attachment(label) || attachment(title)) continue;
        bool skip = false;
        int weightsFound = 0;
        for (const auto &v : files) {
            const auto f = v.toMap();
            if (f.value("role") != "weight") continue;
            ++weightsFound;
            const auto path = f.value("path").toString();
            if (attachment(path.startsWith(repo + "/") ? path.mid(repo.size() + 1) : path)) skip = true;
        }
        if (!weightsFound || weightsFound != m.value("parts",weightsFound).toInt()) continue;
        const auto weights = m.value("bytes").toDouble() / GiB;
        if (skip || weights <= 0) continue;
        const auto projections = m.value("projectors").toList();
        int projection = -1, quality = -1;
        double size = weights;
        for (int j = 0; j < projections.size(); ++j) {
            const auto p = projections[j].toMap();
            const auto cost = p.value("size").toDouble() / GiB;
            const int score = precision(p.value("path").toString().section('/', -1));
            if (cost > 0 && weights + cost <= d.budget() && score > quality) {
                size = weights + cost;
                projection = j;
                quality = score;
            }
        }
        if (isXiaomiOcr(m) && projection < 0) {
            missing |= projections.isEmpty();
            over |= !projections.isEmpty();
            continue;
        }
        int score = fit(d, size, label);
        if (score < 0) { over = true; continue; }
        if (projection >= 0) score += 30;
        if (score <= high) continue;
        high = score;
        auto why = estimate(d, size);
        if (projection >= 0) why += " · 含视觉投影";
        else if (!projections.isEmpty()) why += " · 仅文本可放下";
        const auto editionName = m.value("editionLabel").toString();
        best = {{"ok",true}, {"index",i}, {"score",score}, {"repo",repo},
                {"label",editionName.isEmpty() ? label : label + " · " + editionName},
                {"sizeGiB",size}, {"vision",projection >= 0}, {"projector",qMax(0,projection)},
                {"context",context(d, m, size)}, {"reason",why}};
    }
    if (!best.isEmpty()) return best;
    return unavailable(missing ? "缺少必需的视觉投影，请先补齐组件" :
                       over ? "可用版本预计超出内存预算，请选择更小的模型" : "未找到可确认的主模型权重，请手动选择");
}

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

Map Match::tool(const Device &d, const List &tools, const Map &model, const QString &required,
                const QString &current, bool vision) {
    if (d.ram <= 0) return unavailable("无法获取本机内存，请手动配置");
    Map best;
    int high = -1;
    double size = 0;
    for (const auto &v : model.value("files").toList())
        size += v.toMap()["size"].toDouble() / GiB;
    if (!size) size = model.value("bytes").toDouble() / GiB;
    for (int row = 0; row < tools.size(); ++row) {
        const auto t = tools[row].toMap();
        const auto id = idOf(t);
        const auto family = t.value("matchFamily").toString();
        if ((!required.isEmpty() && required != id) || (!family.isEmpty() && family != model.value("family").toString()) ||
            (t.contains("matchParts") && t.value("matchParts") != model.value("parts")) ||
            (vision && t.value("textOnlyPackage").toBool())) continue;
        const bool draftCapable = t.value("supportsDraft").toBool();
        const bool accelerated = draftCapable && !model.value("draft").toString().isEmpty();
        if (draftCapable && (!d.unified || (!accelerated && (id != current || model.isEmpty())))) continue;
        const auto targets = t.value("minCuda").toList();
        int choice = 0;
        if (!targets.isEmpty()) {
            choice = -1;
            for (int i = 0; i < targets.size(); ++i) {
                const int minimum = targets[i].toInt();
                if (minimum == 0 || (d.cuda >= minimum && d.gpu > 0)) { choice = i; break; }
            }
            if (choice < 0) continue;
        }
        const auto labels = t.value("choices").toStringList();
        if (choice >= labels.size()) continue;
        const auto version = t.value("current").toString();
        const bool packageChange = targets.size() > 1 && !version.isEmpty() &&
                                 (version.endsWith(" cpu") != (targets[choice].toInt() == 0));
        if (t.value("custom").toBool() && version.isEmpty()) continue;
        const bool installed = !version.isEmpty() && !packageChange;
        int score = (installed ? 20 : 0) + (id == current ? 5 : 0) + (accelerated ? 30 : 0);
        if (!family.isEmpty()) score += 3;
        const auto used = size + (accelerated ? model.value("draftGiB").toDouble() : 0.);
        if (accelerated && used > d.budget() && required.isEmpty()) continue;
        const auto ctx = context(d, model, used);
        if (score <= high || ctx.chopped(1).toInt() < t.value("minContextK", 1).toInt()) continue;
        high = score;
        QString reason = model.isEmpty() ? "尚未选择模型，按本机平台推荐" :
                         size > 0 ? estimate(d, used) : "未取得权重大小，按本机总内存估算";
        if (accelerated) reason += " · 已关联草稿模型";
        if (!d.unified && !d.cuda) reason += " · 未确认 CUDA 驱动，建议 CPU";
        if (used > d.budget()) reason += " · 内存压力较高";
        best = {{"ok",true},{"row",row},{"choice",choice},{"platform",labels.at(choice)},
                {"id",id},{"name",t.value("name")},{"installed",installed},{"context",ctx},
                {"vision",vision},{"reason",reason},{"exceeds",used > d.budget()}};
    }
    return best.isEmpty() ? unavailable("当前平台没有可确认的兼容工具") : best;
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

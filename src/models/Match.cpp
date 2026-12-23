#include "MatchInternal.h"
#ifdef Q_OS_MACOS
#include <sys/sysctl.h>
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#elif defined(Q_OS_LINUX)
#include <unistd.h>
#endif
#include <cmath>
using namespace Data;
using namespace MatchDetail;
Match::Device Match::deviceFor(const Map &resources) {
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
#elif defined(Q_OS_LINUX)
    const auto pages = sysconf(_SC_PHYS_PAGES), pageSize = sysconf(_SC_PAGESIZE);
    if (pages > 0 && pageSize > 0) d.ram = double(pages) * pageSize / GiB;
    QFile limit("/sys/fs/cgroup/memory.max");
    if (limit.open(QIODevice::ReadOnly)) {
        const double cap = limit.readLine().trimmed().toDouble() / GiB;
        if (cap > 0) d.ram = qMin(d.ram, cap);
    }
    d.gpu = resources.value("gpuTotal").toDouble() / GiB;
    d.cuda = resources.value("cudaDriver").toInt();
#endif
    Q_UNUSED(resources);
    return d;
}

namespace MatchDetail {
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

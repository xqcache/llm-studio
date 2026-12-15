#include "MacSensors.h"
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <libproc.h>
#include <sys/resource.h>
#include <unistd.h>

namespace Energy {
namespace {
bool process(int pid, const QString &root, proc_bsdinfo &info) {
    if (pid < 2 || proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof info) != sizeof info ||
        info.pbi_uid != getuid() || info.pbi_pid != unsigned(pid) || info.pbi_status == 5)
        return false;
    char path[PROC_PIDPATHINFO_MAXSIZE] = {};
    if (proc_pidpath(pid, path, sizeof path) <= 0)
        return false;
    return QFile::decodeName(path).startsWith(root + "/");
}
QString stringValue(CFStringRef s) { return s ? QString::fromCFString(s) : QString(); }
} // namespace
bool verify(const QVariantMap &record, const QString &root) {
    proc_bsdinfo info{};
    const auto id = record.value("identity").toList();
    return id.size() == 3 && !root.isEmpty() && process(record.value("pid").toInt(), root, info) &&
           info.pbi_uid == id[0].toUInt() && info.pbi_start_tvsec == id[1].toULongLong() &&
           info.pbi_start_tvusec == id[2].toULongLong();
}
// IOReport isn't a stable SDK API. No symbols or unsupported units means no GPU estimate.
struct Sensors::Impl {
    void *lib = dlopen("/usr/lib/libIOReport.dylib", RTLD_LAZY | RTLD_LOCAL);
    template <typename T> T symbol(const char *s) {
        return lib ? reinterpret_cast<T>(dlsym(lib, s)) : nullptr;
    }
    using Dict = CFDictionaryRef;
    using Mutable = CFMutableDictionaryRef;
    using CopyGroup = Dict (*)(CFStringRef, CFStringRef, uint64_t, uint64_t, uint64_t);
    using Subscribe = CFTypeRef (*)(void *, Mutable, Mutable *, uint64_t, CFTypeRef);
    using Sample = Dict (*)(CFTypeRef, Mutable, CFTypeRef);
    using Delta = Dict (*)(Dict, Dict, CFTypeRef);
    using Text = CFStringRef (*)(Dict);
    using Value = int64_t (*)(Dict, int);
    Sample sample = symbol<Sample>("IOReportCreateSamples");
    Delta delta = symbol<Delta>("IOReportCreateSamplesDelta");
    Text name = symbol<Text>("IOReportChannelGetChannelName");
    Text unit = symbol<Text>("IOReportChannelGetUnitLabel");
    Value value = symbol<Value>("IOReportSimpleGetIntegerValue");
    CFTypeRef subscription = nullptr;
    Mutable channels = nullptr, subscribed = nullptr;
    Dict previous = nullptr;
    QHash<quint64, quint64> cpu;
    Impl() {
        const auto copy = symbol<CopyGroup>("IOReportCopyChannelsInGroup");
        const auto subscribe = symbol<Subscribe>("IOReportCreateSubscription");
        if (!copy || !subscribe || !sample || !delta || !name || !unit || !value)
            return;
        if (auto group = copy(CFSTR("Energy Model"), nullptr, 0, 0, 0)) {
            channels = CFDictionaryCreateMutableCopy(nullptr, 0, group);
            CFRelease(group);
            if (channels)
                subscription = subscribe(nullptr, channels, &subscribed, 0, nullptr);
        }
    }
    ~Impl() {
        if (previous)
            CFRelease(previous);
        if (subscription)
            CFRelease(subscription);
        if (subscribed)
            CFRelease(subscribed);
        if (channels)
            CFRelease(channels);
        if (lib)
            dlclose(lib);
    }
};
Sensors::Sensors() : d(std::make_unique<Impl>()) {}
Sensors::~Sensors() = default;
std::optional<double> Sensors::gpuJoules() {
    if (!d->subscription)
        return {};
    auto now = d->sample(d->subscription, d->channels, nullptr);
    auto before = std::exchange(d->previous, now);
    if (!before)
        return {};
    auto diff = now ? d->delta(before, now, nullptr) : nullptr;
    CFRelease(before);
    if (!diff)
        return {};
    auto cleanup = qScopeGuard([&] { CFRelease(diff); });
    auto list = static_cast<CFArrayRef>(CFDictionaryGetValue(diff, CFSTR("IOReportChannels")));
    if (!list || CFGetTypeID(list) != CFArrayGetTypeID())
        return {};
    for (CFIndex i = 0; i < CFArrayGetCount(list); i++) {
        auto ch = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(list, i));
        if (stringValue(d->name(ch)) != "GPU Energy")
            continue;
        auto unit = stringValue(d->unit(ch));
        const double scale = unit == "mJ"                                     ? 1e3
                             : unit == "nJ"                                   ? 1e9
                             : (unit == "µJ" || unit == "uJ" || unit == "μJ") ? 1e6
                             : unit == "J"                                    ? 1.
                                                                              : 0.;
        const auto n = d->value(ch, 0);
        if (!scale || n < 0)
            return {};
        return n / scale;
    }
    return {};
}
std::optional<double> Sensors::cpuJoules(int pid, const QString &root) {
    QHash<quint64, quint64> next;
    double delta = 0;
    bool valid = false;
    auto collect = [&](auto &&collect, int target, int parent, int depth) -> void {
        proc_bsdinfo info{};
        if (!process(target, root, info) || (parent && info.pbi_ppid != unsigned(parent)))
            return;
        rusage_info_v6 usage{};
        if (!proc_pid_rusage(target, RUSAGE_INFO_V6, reinterpret_cast<rusage_info_t *>(&usage))) {
            const auto key = usage.ri_proc_start_abstime;
            const auto n = usage.ri_energy_nj;
            next.insert(key, n);
            if (d->cpu.contains(key) && n >= d->cpu.value(key)) {
                delta += (n - d->cpu.value(key)) / 1e9;
                valid = true;
            }
        }
        if (depth >= 3)
            return;
        pid_t kids[32] = {};
        auto count = proc_listchildpids(target, kids, sizeof kids);
        for (int i = 0; i < qMin(32, count) && kids[i] > 1; ++i)
            collect(collect, kids[i], target, depth + 1);
    };
    collect(collect, pid, 0, 0);
    d->cpu = std::move(next);
    if (valid)
        return delta;
    return {};
}
} // namespace Energy

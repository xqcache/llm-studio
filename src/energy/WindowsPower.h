#pragma once
#include <QtCore>
#include <qt_windows.h>
#include <powrprof.h>
#include <optional>
#include <cstring>

namespace Energy {
inline const QStringList &systemChannels() {
    static const QStringList names{"System", "Whole System", "System Power", "Platform", "Platform Power",
        "Total System Power", "System Total Power", "Whole System Power", "System Input Power",
        "Total System Power (PSYS)", "PSYS", "PSU Input Power", "AC Input Power"};
    return names;
}

inline std::optional<double> emiWatts(quint64 oldEnergy, quint64 oldTime, quint64 energy, quint64 time) {
    // EMI uses pWh and 100 ns ticks. Polling faster than the meter must not
    // shorten the interval or cause a spike on its next update.
    if (time <= oldTime || time - oldTime > 100000000 || energy <= oldEnergy) return {};
    const double watts = (energy - oldEnergy) * 0.036 / (time - oldTime);
    return watts < 5000 ? std::optional<double>(watts) : std::nullopt;
}

inline std::optional<double> dischargeWatts(const SYSTEM_BATTERY_STATE &b) {
    if (!b.BatteryPresent || b.AcOnLine || !b.Discharging || b.Charging || b.Rate == 0xffffffffu) return {};
    const double watts = qAbs(double(qint32(b.Rate))) / 1000.;
    if (watts > 0 && watts < 5000) return watts;
    return {};
}

// Optional HWiNFO SM2 mapping. Use the original sensor label, not a user
// alias. Read the packed prefix only; newer revisions append extra fields.
namespace Sm2 {
#pragma pack(push, 1)
struct Header {
    quint32 signature, version, revision;
    qint64 updated;
    quint32 sensorOffset, sensorStride, sensors, offset, stride, count;
};
struct Reading {
    quint32 type, sensor, id;
    char label[128], alias[128], unit[16];
    double watts;
};
#pragma pack(pop)
static_assert(sizeof(Header) == 44 && sizeof(Reading) == 292);

inline std::optional<double> parse(QByteArrayView data, qint64 now) {
    Header h{};
    if (data.size() < qsizetype(sizeof(h))) return {};
    std::memcpy(&h, data.data(), sizeof(h));
    if (h.signature != 0x53695748 || h.updated < now - 15 || h.updated > now + 1 ||
        h.offset < sizeof(h) || h.offset > data.size() || h.stride < sizeof(Reading) ||
        h.count > 16384 || h.count > (data.size() - h.offset) / h.stride) return {};
    for (quint32 i = 0; i < h.count; ++i) {
        Reading r{};
        std::memcpy(&r, data.data() + h.offset + qsizetype(i) * h.stride, sizeof(r));
        if (r.type != 5 || r.sensor >= h.sensors || r.unit[0] != 'W' || r.unit[1] ||
            !(r.watts > 0 && r.watts < 5000)) continue;
        const auto label = QString::fromLatin1(r.label, sizeof(r.label)).section(QChar::Null, 0, 0).simplified();
        if (systemChannels().contains(label, Qt::CaseInsensitive)) return r.watts;
    }
    return {};
}

inline std::optional<double> readWatts() {
    auto mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Global\\HWiNFO_SENS_SM2");
    if (!mapping) return {};
    auto close = qScopeGuard([&] { CloseHandle(mapping); });
    auto guard = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, L"Global\\HWiNFO_SM2_MUTEX");
    auto release = qScopeGuard([&] { if (guard) CloseHandle(guard); });
    if (guard) {
        auto status = WaitForSingleObject(guard, 0);
        if (status != WAIT_OBJECT_0 && status != WAIT_ABANDONED) return {};
    }
    auto unlock = qScopeGuard([&] { if (guard) ReleaseMutex(guard); });
    auto view = static_cast<const char *>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
    if (!view) return {};
    auto unmap = qScopeGuard([&] { UnmapViewOfFile(view); });
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(view, &info, sizeof(info)) || info.RegionSize > 64 * 1024 * 1024) return {};
    return parse(QByteArrayView(view, qsizetype(info.RegionSize)), QDateTime::currentSecsSinceEpoch());
}
}
}

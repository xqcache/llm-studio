#pragma once
#include <QtCore>
#include <optional>
#ifdef Q_OS_MACOS
#include <IOKit/IOKitLib.h>
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#include <powrprof.h>
#include <setupapi.h>
#include <winioctl.h>
#include <emi.h>
#endif

namespace Energy {
// PSTR reports total system input on supported Apple hardware. Never
// substitute SoC energy or GPU board power for this independent channel.
#ifdef Q_OS_WIN
// Only use explicitly named counters. Never sum package and subcomponent channels.
class Emi {
    HANDLE device = INVALID_HANDLE_VALUE;
    int index = -1, count = 0;
    quint64 previous = 0;
    QElapsedTimer clock;
    bool query(DWORD code,void *out,DWORD size) const {
        DWORD actual = 0;
        return DeviceIoControl(device,code,nullptr,0,out,size,&actual,nullptr) && actual == size;
    }
  public:
    explicit Emi(const QStringList &names) {
        constexpr GUID guid{0x45bd8344,0x7ed6,0x49cf,{0xa4,0x40,0xc2,0x76,0xc9,0x33,0xb0,0x53}};
        auto set = SetupDiGetClassDevsW(&guid,nullptr,nullptr,DIGCF_PRESENT|DIGCF_DEVICEINTERFACE);
        if (set==INVALID_HANDLE_VALUE) return;
        auto cleanup = qScopeGuard([&]{SetupDiDestroyDeviceInfoList(set);});
        SP_DEVICE_INTERFACE_DATA data{};
        data.cbSize = sizeof(data);
        for (DWORD i=0; SetupDiEnumDeviceInterfaces(set,nullptr,&guid,i,&data); ++i) {
            DWORD size = 0;
            SetupDiGetDeviceInterfaceDetailW(set,&data,nullptr,0,&size,nullptr);
            if (size<sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W) || size>65536) continue;
            QByteArray buf(size,0);
            auto *info = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W *>(buf.data());
            info->cbSize = sizeof(*info);
            if (!SetupDiGetDeviceInterfaceDetailW(set,&data,info,size,nullptr,nullptr)) continue;
            device = CreateFileW(info->DevicePath,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                                 nullptr,OPEN_EXISTING,0,nullptr);
            if (device==INVALID_HANDLE_VALUE) continue;
            auto close = qScopeGuard([&]{if (index<0) {CloseHandle(device);device=INVALID_HANDLE_VALUE;}});
            EMI_VERSION ver{};
            EMI_METADATA_SIZE n{};
            if (!query(IOCTL_EMI_GET_VERSION,&ver,sizeof(ver)) ||
                !query(IOCTL_EMI_GET_METADATA_SIZE,&n,sizeof(n)) || n.MetadataSize>65536 ||
                n.MetadataSize<sizeof(EMI_METADATA_V1)) continue;
            QByteArray meta(n.MetadataSize,0);
            if (!query(IOCTL_EMI_GET_METADATA,meta.data(),n.MetadataSize)) continue;
            auto match = [&](const WCHAR *p, int bytes) {
                if (bytes<=0 || bytes%2 || reinterpret_cast<const char *>(p)+bytes>meta.constData()+meta.size()) return false;
                const auto text = QString::fromWCharArray(p,bytes/2).section(QChar::Null,0,0).trimmed();
                return names.contains(text,Qt::CaseInsensitive);
            };
            if (ver.EmiVersion==1) {
                auto *m = reinterpret_cast<EMI_METADATA_V1 *>(meta.data());
                count = 1;
                if (m->MeasurementUnit==EmiMeasurementUnitPicowattHours &&
                    match(m->MeteredHardwareName,m->MeteredHardwareNameSize)) index=0;
            } else if (ver.EmiVersion==2 && n.MetadataSize>=sizeof(EMI_METADATA_V2)) {
                auto *m = reinterpret_cast<EMI_METADATA_V2 *>(meta.data());
                count = m->ChannelCount;
                auto *ch=m->Channels;
                for (int j=0;j<count && count<=256;++j) {
                    if (reinterpret_cast<char *>(ch)+sizeof(*ch)>meta.data()+meta.size()) break;
                    if (ch->MeasurementUnit==EmiMeasurementUnitPicowattHours &&
                        match(ch->ChannelName,ch->ChannelNameSize)) {index=j;break;}
                    if (ch->ChannelNameSize>meta.size()) break;
                    ch=EMI_CHANNEL_V2_NEXT_CHANNEL(ch);
                }
            }
            if (index>=0) return;
        }
    }
    ~Emi(){if (device!=INVALID_HANDLE_VALUE) CloseHandle(device);}
    std::optional<double> watts() {
        if (index<0) return {};
        QVector<EMI_CHANNEL_MEASUREMENT_DATA> data(count);
        if (!query(IOCTL_EMI_GET_MEASUREMENT,data.data(),count*sizeof(data[0]))) {clock.invalidate();return {};}
        auto energy = data[index].AbsoluteEnergy;
        auto old = std::exchange(previous,energy);
        if (!clock.isValid()) {clock.start();return {};}
        auto ms=clock.restart();
        if (ms<=0 || ms>10000 || energy<=old) return {};
        double power=(energy-old)*3.6e-6/ms;
        if (power<5000) return power;
        return {};
    }
};
#endif
inline std::optional<double> machineWatts() {
#ifdef Q_OS_MACOS
    struct Packet {
        quint32 key;
        quint8 version[6];
        quint16 pad;
        quint8 limits[16];
        struct { quint32 size, type; quint8 flags; } info;
        quint8 result, status, command;
        quint32 value;
        unsigned char bytes[32];
    };
    static_assert(sizeof(Packet)==80);
    auto service = IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("AppleSMC"));
    if (!service) return {};
    io_connect_t connection = 0;
    auto rc = IOServiceOpen(service,mach_task_self(),0,&connection);
    IOObjectRelease(service);
    if (rc != KERN_SUCCESS) return {};
    auto cleanup = qScopeGuard([&]{ IOServiceClose(connection); });
    Packet in{}, out{};
    in.key = 0x50535452; // PSTR
    auto call = [&](quint8 command) {
        in.command = command;
        size_t size = sizeof(out);
        return IOConnectCallStructMethod(connection,2,&in,sizeof(in),&out,&size)==KERN_SUCCESS &&
               size==sizeof(out) && !out.result;
    };
    if (!call(9)) return {};
    in.info = out.info;
    if (in.info.size!=4 || in.info.type!=0x666c7420 || !call(5)) return {};
    float watts;
    memcpy(&watts,out.bytes,sizeof(watts));
    if (qIsFinite(watts) && watts>0 && watts<5000) return watts;
#elif defined(Q_OS_WIN)
    // Battery discharge covers the system while unplugged, never AC input.
    static Emi system({"System","Whole System","System Power","Platform"});
    if (auto w = system.watts()) return w;
    SYSTEM_BATTERY_STATE battery{};
    if (CallNtPowerInformation(SystemBatteryState,nullptr,0,&battery,sizeof(battery))==0 &&
        battery.BatteryPresent && !battery.AcOnLine && battery.Discharging &&
        battery.Rate != 0xffffffffu) {
        const double watts = qAbs(double(qint32(battery.Rate)))/1000.;
        if (watts > 0 && watts < 5000) return watts;
    }
#endif
    return {};
}
#ifdef Q_OS_WIN
class WindowsSensors {
    QLibrary lib;
    void *device = nullptr;
    using Query = int (*)(void *, unsigned *);
    Query query = nullptr;
    using End = int (*)();
    End end = nullptr;
  public:
    HANDLE job = nullptr;
    Emi cpu{QStringList{"CPU", "Processor", "CPU Package"}};
    quint64 lastTotal=0,lastJob=0;
    QElapsedTimer elapsed;
    std::optional<double> jobCpuJoules() {
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
        FILETIME idle{}, kernel{}, user{};
        if (!job || !QueryInformationJobObject(job,JobObjectBasicAccountingInformation,&info,sizeof(info),nullptr)
            || !GetSystemTimes(&idle,&kernel,&user)) return {};
        auto time=[](FILETIME t){return (quint64(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
        auto total=time(kernel)+time(user);
        quint64 used=info.TotalKernelTime.QuadPart+info.TotalUserTime.QuadPart;
        auto oldTotal=std::exchange(lastTotal,total), oldJob=std::exchange(lastJob,used);
        auto w=cpu.watts();
        if (!elapsed.isValid()) {elapsed.start();return {};}
        double dt=elapsed.restart()/1000.;
        if (!w || total<=oldTotal || used<oldJob) return {};
        return *w*dt*qMin(1.,double(used-oldJob)/(total-oldTotal));
    }
    explicit WindowsSensors(HANDLE owner=nullptr) : job(owner) {
        wchar_t dir[MAX_PATH];
        const auto length = GetSystemDirectoryW(dir, MAX_PATH);
        if (!length || length >= MAX_PATH) return;
        lib.setFileName(QString::fromWCharArray(dir) + "/nvml.dll");
        auto init = reinterpret_cast<int (*)()>(lib.resolve("nvmlInit_v2"));
        auto get = reinterpret_cast<int (*)(unsigned, void **)>(lib.resolve("nvmlDeviceGetHandleByIndex_v2"));
        auto shutdown = reinterpret_cast<End>(lib.resolve("nvmlShutdown"));
        if (init && get && shutdown && init()==0) {
            end = shutdown;
            if (!get(0,&device))
                query = reinterpret_cast<Query>(lib.resolve("nvmlDeviceGetPowerUsage"));
        }
    }
    ~WindowsSensors() { if (end) end(); }
    std::optional<double> gpuWatts() const {
        unsigned mw = 0;
        if (query && !query(device,&mw) && mw && mw < 5000000) return mw/1000.;
        return {};
    }
};
#endif
}

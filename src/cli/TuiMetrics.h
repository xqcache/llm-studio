#pragma once
#include "Console.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif defined(Q_OS_MACOS)
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <CoreFoundation/CFNumber.h>
#include <IOKit/IOKitLib.h>
#endif

namespace Cli::Tui {
struct Resources {
    quint64 idle=0,total=0;
    double ram=-1, gpu=-1;
    QString chip;
#ifdef Q_OS_MACOS
    static double gpuLoad() {
        io_iterator_t it=IO_OBJECT_NULL;
        if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching("IOAccelerator"),&it)!=KERN_SUCCESS)
            return -1;
        double load=-1;
        while (auto accelerator=IOIteratorNext(it)) {
            auto stats=IORegistryEntryCreateCFProperty(accelerator,CFSTR("PerformanceStatistics"),kCFAllocatorDefault,0);
            IOObjectRelease(accelerator);
            if (!stats) continue;
            if (CFGetTypeID(stats)==CFDictionaryGetTypeID()) {
                auto value=CFDictionaryGetValue(static_cast<CFDictionaryRef>(stats),CFSTR("Device Utilization %"));
                double percent=0;
                if (value && CFGetTypeID(value)==CFNumberGetTypeID()
                    && CFNumberGetValue(static_cast<CFNumberRef>(value),kCFNumberDoubleType,&percent)
                    && percent>=0 && percent<=100)
                    load=qMax(load,percent/100.);
            }
            CFRelease(stats);
        }
        IOObjectRelease(it);
        return load;
    }
#endif
    static Resources read(double capacity,bool overview=false) {
        Resources r;
#ifdef Q_OS_LINUX
        QFile stat("/proc/stat");
        if (stat.open(QIODevice::ReadOnly)) {
            const auto parts=stat.readLine().simplified().split(' ');
            for (int i=1;i<=8;++i) r.total+=parts.value(i).toULongLong();
            r.idle=parts.value(4).toULongLong()+parts.value(5).toULongLong();
        }
        QFile mem("/proc/meminfo");
        if (mem.open(QIODevice::ReadOnly)) {
            const auto data=mem.readAll();
            auto field=[&](QByteArray key) {
                for (const auto &line : data.split('\n'))
                    if (line.startsWith(key)) return line.simplified().split(' ').value(1).toDouble();
                return 0.;
            };
            auto total=field("MemTotal:"),available=field("MemAvailable:");
            if (total>0 && available>0) r.ram=1-available/total;
            if (capacity*1048576.<total-1) {
                QFile current("/sys/fs/cgroup/memory.current");
                r.ram=capacity>0 && current.open(QIODevice::ReadOnly)?
                    current.readAll().trimmed().toDouble()/(capacity*1073741824.):-1;
            }
        }
#elif defined(Q_OS_MACOS)
        if (overview) {
            char brand[128]={};
            size_t length=sizeof brand;
            if (!sysctlbyname("machdep.cpu.brand_string",brand,&length,nullptr,0))
                r.chip=QString::fromUtf8(brand,qsizetype(length)).remove(QChar::Null).trimmed();
            r.gpu=gpuLoad();
        }
        const auto host=mach_host_self();
        host_cpu_load_info_data_t cpu{};
        mach_msg_type_number_t n=HOST_CPU_LOAD_INFO_COUNT;
        if (host_statistics(host,HOST_CPU_LOAD_INFO,reinterpret_cast<host_info_t>(&cpu),&n)==KERN_SUCCESS) {
            for (auto value : cpu.cpu_ticks) r.total+=value;
            r.idle=cpu.cpu_ticks[CPU_STATE_IDLE];
        }
        vm_statistics64_data_t vm{};
        n=HOST_VM_INFO64_COUNT;
        if (capacity>0 && host_statistics64(host,HOST_VM_INFO64,reinterpret_cast<host_info64_t>(&vm),&n)==KERN_SUCCESS)
            r.ram=1-(double(vm.free_count)+vm.inactive_count)*vm_page_size/(capacity*1073741824.);
        mach_port_deallocate(mach_task_self(),host);
#elif defined(Q_OS_WIN)
        FILETIME a,b,c;
        auto ticks=[](FILETIME f){ return (quint64(f.dwHighDateTime)<<32)|f.dwLowDateTime; };
        if (GetSystemTimes(&a,&b,&c)) { r.idle=ticks(a); r.total=ticks(b)+ticks(c); }
        MEMORYSTATUSEX memory{sizeof(MEMORYSTATUSEX)};
        if (GlobalMemoryStatusEx(&memory)) r.ram=memory.dwMemoryLoad/100.;
#endif
        Q_UNUSED(capacity);
        Q_UNUSED(overview);
        return r;
    }
};
struct Sample {
    qint64 time;
    double watts=-1, speed=-1;
    QHash<QString,double> rates;
};

// Keep the actual peak per time bucket. Fill only the space between
// consecutive, on-time readings. An unavailable sample breaks the line.
template<class Read>
QList<double> chartBins(const QList<Sample> &samples,int columns,qint64 duration,int refresh,Read read) {
    QList<double> bins(columns,-1.);
    if (samples.isEmpty()) return bins;
    int previous=-1;
    double prior=-1;
    qint64 time=0;
    for (const auto &s : samples) {
        const auto age=samples.last().time-s.time;
        if (age<0 || age>=duration) continue;
        const int i=columns-1-int(age*columns/duration);
        const double value=read(s);
        if (value<0 || !qIsFinite(value)) { previous=-1; continue; }
        if (previous>=0 && refresh>0 && s.time>time && s.time-time<=refresh*1500) {
            for (int j=previous+1;j<i;++j)
                bins[j]=prior+(value-prior)*(j-previous)/(i-previous);
        }
        bins[i]=qMax(bins[i],value);
        previous=i;
        prior=value;
        time=s.time;
    }
    return bins;
}

}

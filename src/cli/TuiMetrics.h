#pragma once
#include "Console.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif defined(Q_OS_MACOS)
#include <mach/mach.h>
#endif

namespace Cli::Tui {
struct Resources {
    quint64 idle=0,total=0;
    double ram=-1;
    static Resources read(double capacity) {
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
        return r;
    }
};
struct Sample {
    qint64 time;
    double watts=-1, speed=-1;
    QHash<QString,double> rates;
};
}


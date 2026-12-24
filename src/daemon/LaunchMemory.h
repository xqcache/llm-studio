#pragma once
#include "Protocol.h"
#include "models/Match.h"

// Weight file sizes are a planning estimate. They do not measure resident memory
// or include KV cache, intermediate tensors and allocations by other applications.
namespace LaunchMemory {
using Data::Map;
inline QString describe(const Map &reply, bool zh) {
    const auto report=reply.value("memory").toMap();
    if (report.isEmpty()) {
        if (reply.value("error")=="Model weights exceed memory budget")
            return zh ? "旧版后台限制了内存预算，请空闲时运行 modelisle daemon restart"
                      : "Old memory limit. When idle, run modelisle daemon restart";
        return reply.value("error").toString();
    }
    auto value=[&](const char *key){return QString::number(report.value(key).toDouble(),'f',1);};
    const auto total=value("totalGiB");
    if (report.value("ramGiB").toDouble()<=0)
        return (zh ? QString("权重合计 %1 GiB，无法读取内存容量") : QString("Weights %1 GiB, RAM unknown")).arg(total);
    if (report.value("blocked").toBool())
        return (zh ? QString("权重合计 %1 GiB 超过内存 %2 GiB，请先停止其他实例或换更小的模型")
                   : QString("Weights %1 GiB exceed %2 GiB RAM. Stop other instances or use smaller weights."))
                .arg(total,value("ramGiB"));
    return (zh ? QString("权重合计 %1，建议预算 %2，内存 %3 GiB")
               : QString("Weights %1, budget %2, RAM %3 GiB"))
            .arg(total,value("budgetGiB"),value("ramGiB"));
}

inline QString risk(bool zh) {
    return zh ? "缓存还需内存，可能卡顿。仍要启动？"
              : "May stall or fail. Start anyway?";
}

inline Map check(const Match::Device &device, const QString &id, qint64 bytes, qint64 active,
                 const QString &ack) {
    constexpr double GiB=1073741824.;
    const double total=bytes/GiB+active/GiB;
    if (device.ram>0 && total<=device.budget()) return {};
    const bool blocked=device.ram>0 && total>device.ram;
    // Consent applies only to this launch and this aggregate weight estimate.
    const auto token=Data::digest(id+":"+QString::number(bytes)+":"+QString::number(active)+":"+
                                  QString::number(device.ram,'g',17));
    if (!blocked && ack==token) return {};
    Map report{{"totalGiB",total},{"newGiB",bytes/GiB},{"activeGiB",active/GiB},
               {"ramGiB",device.ram},{"budgetGiB",device.budget()},{"blocked",blocked}};
    Map reply{{"code",blocked?3:5},{"memory",report}};
    if (!blocked) reply["memoryConfirmation"]=token;
    reply["error"]=describe(reply,false);
    return reply;
}
}

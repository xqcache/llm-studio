#pragma once
#include <QtCore>
#include <optional>
#include <memory>
namespace Energy {
class Sensors {
    struct Impl;
    std::unique_ptr<Impl> d;

  public:
    Sensors();
    ~Sensors();
    std::optional<double> gpuJoules();
    std::optional<double> cpuJoules(int pid, const QString &root);
};
bool verify(const QVariantMap &record, const QString &root);
} // namespace Energy

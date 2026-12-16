#pragma once
#include "core/Data.h"
#include <optional>

namespace Energy {
using namespace Data;
QString sessionId(const QString &engine, const Map &record);
struct Load {
    qint64 input = 0, output = 0;
    double prefillMs = 0, decodeMs = 0;
    bool busy = false;
    static std::optional<Load> fromStatus(const Map &status, int expectedPid);
};
struct Reading {
    QDateTime at;
    double elapsed = 0;
    std::optional<double> cpuJ, gpuJ;
    std::optional<Load> load;
    std::optional<double> systemW;
    // Used only for attribution. The independent machine series owns systemWh.
    std::optional<double> serviceSystemW = {};
};
class Meter {
  public:
    Map snapshot;
    explicit Meter(Map restored, List idle);
    void add(const Reading &sample);
    List idleSamples() const { return idle; }

  private:
    std::optional<Load> previous;
    QDateTime last;
    List idle;
    std::optional<double> baseline() const;
};
// Sessions may outlive a window and can cross date boundaries.
Map report(const List &sessions, const QString &model, const QString &session, QDate today);
} // namespace Energy

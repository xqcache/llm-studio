#pragma once
#include "energy/Energy.h"
#ifdef Q_OS_MACOS
#include "energy/MacSensors.h"
#endif

class Telemetry {
    using Map = Data::Map;
    Energy::Meter meter{{},{}};
    QElapsedTimer elapsed, saved;
    Map previous;
    QString engine, session;
    qint64 pid;
#ifdef Q_OS_MACOS
    Energy::Sensors sensors;
#endif
  public:
    Telemetry(Map &info,qint64 child);
    ~Telemetry();
    void sample(Map &info,const Map &counters,bool exclusive,std::optional<double> machine);
};

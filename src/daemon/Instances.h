#pragma once
#include "Protocol.h"
#include <QtNetwork>
class Telemetry;

// Own only children started by this daemon. An existing GUI process or
// unrelated listener is never adopted, killed, or reconfigured.
class Instances : public QObject {
    using Map = Data::Map;
    struct Instance {
        QProcess *child = nullptr;
        Map info;
        QElapsedTimer activity;
        qint64 bytes = 0;
        bool probing = false;
        QSharedPointer<QLockFile> lease, engineLease;
        QString leaseKey;
        QSharedPointer<Telemetry> telemetry;
    };
    QMap<QString, Instance> jobs;
    QNetworkAccessManager loopback;
    QDateTime previousMachine;
    Map launch(const Map &request);
    void stop(Instance &job);
  public:
    QVariant systemWatts;
    Instances();
    bool busy() const;
    Data::List list() const;
    Map command(const Map &request);
    void tick(bool imageActive);
};

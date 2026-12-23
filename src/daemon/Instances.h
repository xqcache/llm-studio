#pragma once
#include "Protocol.h"
#include <QtNetwork>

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
    };
    QMap<QString, Instance> jobs;
    QNetworkAccessManager loopback;
    Map launch(const Map &request);
    void stop(Instance &job);
  public:
    Instances();
    bool busy() const;
    Data::List list() const;
    Map command(const Map &request);
    void tick();
};

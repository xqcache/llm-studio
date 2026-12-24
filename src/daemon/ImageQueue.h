#pragma once
#include "images/Pictures.h"
#include <memory>

class ImageQueue : public QObject {
    using Map=Data::Map;
    std::unique_ptr<Pictures> pictures;
    QString problem, latest, failed;
    QList<Map> recent;
    QHash<QString,QString> references;
    void create();
    void complete(Map job, const QString &error);
    Map snapshot() const;
  public:
    Map command(const Map &request);
    bool busy() const { return pictures && (pictures->listening() || !pictures->jobs.isEmpty()); }
    bool loaded() const { return pictures && pictures->loaded(); }
    bool generating() const { return pictures && pictures->generating(); }
};

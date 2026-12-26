#pragma once
#include "models/Library.h"
#include <memory>

class Downloads {
    std::unique_ptr<QLockFile> lock;
    std::unique_ptr<Library> library;
    QString lastError;
    Data::List inactive;
    QDateTime savedAt;
    Data::List statuses() const;
    QHash<QString,Data::Map> failed;
    QHash<QString,QString> draftRevisions, draftEngines;
    int active() const;
  public:
    bool busy() const { return active() != 0; }
    void release();
    Data::Map snapshot();
    Data::Map command(const Data::Map &request);
};

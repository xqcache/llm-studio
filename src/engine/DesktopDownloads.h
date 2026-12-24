#pragma once
#include "models/Library.h"

// One serialized request stream keeps delayed snapshots from undoing a click.
// Only modelisled writes staging files, download records and completed models.
class DesktopDownloads final : public QObject {
    Library &library;
    QTimer poll;
    QQueue<Data::Map> commands;
    QFutureWatcher<Data::Map> watcher;
    bool initial = true, running = false;
    QDateTime catalogTime, settingsTime;
    QString lastError;
    void submit(Data::Map command);
    void synchronize();
  public:
    explicit DesktopDownloads(Library &library);
};

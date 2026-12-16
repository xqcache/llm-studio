#pragma once
#include "Data.h"

namespace Data {
// One migration, held until the user decides whether to keep the originals.
class WorkspaceMove {
    const QString source, target;
    QStringList roots;
    QMap<QString,QString> original, published;
    std::unique_ptr<QLockFile> destinationLock;
    std::unique_ptr<Guard> guard;
    QMap<QString,QString> inventory(const QString &base) const;

  public:
    explicit WorkspaceMove(const QString &folder);
    QString copy(QPromise<QString> &progress);
    QString trashOriginals();
    bool completed = false;
};
}

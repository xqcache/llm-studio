#pragma once
#include "core/Data.h"

namespace ModelRemoval {
enum class Error { None, Invalid, External, InUse, Busy, Changed, Write };
struct Plan {
    QStringList files, shared;
    qint64 bytes = 0;
    Error error = Error::None;
    bool operator==(const Plan &) const = default;
};

QString message(Error error, bool chinese);
bool restricted(const QString &id);
bool filesInUse(const Data::Map &model);
QString fileLeaseKey(const QString &absolutePath);
Plan preview(const Data::List &items, const QString &id);
// The caller owns studio.lock. Revalidate the preview under the library lock.
Error apply(Data::List &items, const QString &id, const Plan &plan, QString &retained);
}

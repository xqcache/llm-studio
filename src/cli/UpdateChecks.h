#pragma once
#include "Console.h"

namespace Cli {
// A partial check still returns every row, including errors. Scripts can
// distinguish an unknown version from a successful no-update result.
inline int reportChecks(const List &results, bool engines = false) {
    List rows;
    int updates = 0, errors = 0, unknown = 0;
    for (const auto &entry : results) {
        auto row = entry.toMap();
        QString status, detail;
        if (row.contains("error")) {
            ++errors;
            status = json ? "error" : tr("Failed","检查失败");
            detail = row.value("error").toString();
        } else if (!row.contains("available")) {
            ++unknown;
            status = json ? "unknown" : tr("Unknown","无法判断");
            detail = row.value("reason").toString();
        } else if (row.value("available").toBool()) {
            ++updates;
            status = json ? "update" : tr("Update","可更新");
            detail = row.value("changedFiles").toStringList().join(", ");
        } else status = json ? "current" : tr("Current","已是最新");
        row["status"] = status;
        if (!json) {
            row["detail"] = detail;
            if (!engines) {
                for (const auto key : {"current","revision"})
                    row[key] = row.value(key).toString().left(10);
                if (row.value("kind")=="draft") {
                    row["kind"] = "DFlash2/"+row.value("engine").toString();
                    const auto models = row.value("linkedModels").toStringList();
                    if (!models.isEmpty()) row["id"] = models.join(", ");
                    else if (!row.value("repo").toString().isEmpty()) row["id"] = row.value("repo");
                }
            }
        }
        rows << row;
    }
    if (json || !rows.isEmpty())
        table(rows,engines ? QStringList{"id","current","version","status","detail"}
                           : QStringList{"kind","id","current","revision","status","detail"});
    if (!json) {
        const auto summary = tr("%1 total, %2 updates, %3 unknown, %4 failed",
                                "共 %1 项，%2 项可更新，%3 项无法判断，%4 项检查失败");
        send(stderr,(summary.arg(rows.size()).arg(updates).arg(unknown).arg(errors)+"\n").toUtf8());
    }
    return errors ? 1 : 0;
}
} // namespace Cli

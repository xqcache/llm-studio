#pragma once
#include "Data.h"
#include <optional>

namespace History {
using namespace Data;
bool usage(const QString &engine, Map &hours, qint64 &revision);
bool count(const QString &engine, const QString &session, const Map &counters, bool managed);
void closeForMove();
bool save(const Map &snapshot);
bool machine(const QDateTime &at, std::optional<double> watts, QDateTime &previous, bool idle = false);
void lockBaseline(Map &state, qint64 startedMs);
List legacySystemDays();
bool restore(const QString &id, Map &snapshot);
bool changes(const QString &engine, qint64 &revision, List &sessions);
void sample(const QString &engine, const QString &model, const Map &metrics);
bool append(const QString &engine, const QString &model, const QString &id,
            const QString &prompt, const QString &answer, bool image);
bool recentChats(List &out);
List chats(const QString &engine, const QString &model);
List messages(const QString &id);
List pictures(const QString &kind);
bool picture(const QString &kind, const QString &id, const Map &record);
bool erase(const QString &id);
}

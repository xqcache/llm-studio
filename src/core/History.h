#pragma once
#include "Data.h"
#include <optional>

namespace History {
using namespace Data;
struct DailyTotals {
    std::optional<double> systemWh;
    std::optional<qint64> outputTokens;
};
DailyTotals today();
bool usage(const QString &engine, Map &hours, qint64 &revision);
bool count(const QString &engine, const QString &session, const Map &counters, bool managed, const Map *instancePrior = nullptr);
void closeForMove();
bool save(const Map &snapshot);
bool machine(const QDateTime &at, std::optional<double> watts, QDateTime &previous, bool idle = false);
void lockBaseline(Map &state, qint64 startedMs);
List legacySystemDays();
bool restore(const QString &id, Map &snapshot);
bool changes(const QString &engine, qint64 &revision, List &sessions);
void sample(const QString &engine, const QString &model, const Map &metrics);
// An empty id starts an archive. A nonempty id can only extend an existing one.
bool append(const QString &engine, const QString &model, QString &id,
            const QString &prompt, const QString &answer, bool image);
bool recentChats(List &out);
struct ChatRemoval {
    std::optional<QString> id; // nullopt selects the entire workspace
    QMap<QString, qint64> sessions;
};
bool planChatRemoval(ChatRemoval &plan);
bool eraseChats(const ChatRemoval &plan, bool &changed);
List chats(const QString &engine, const QString &model);
List messages(const QString &id);
List pictures(const QString &kind);
Map pictureRecord(const QString &kind, const QString &id);
bool picture(const QString &kind, const QString &id, const Map &record);
bool erase(const QString &id);
}

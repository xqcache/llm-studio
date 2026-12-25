#pragma once
#include "core/Data.h"
#include "core/Language.h"
#include <atomic>
#include <cstdio>
#ifdef Q_OS_WIN
#include <io.h>
#else
#include <unistd.h>
#endif

namespace Cli {
using namespace Data;
struct Failure {
    int code;
    QString message;
};
inline bool terminal(FILE *stream = stdin) {
#ifdef Q_OS_WIN
    return _isatty(_fileno(stream)) != 0;
#else
    return isatty(fileno(stream));
#endif
}
// Keep any text read ahead between a selection, a confirmation and a chat.
inline QTextStream &consoleInput() {
    static QTextStream stream(stdin);
    return stream;
}
inline std::atomic_bool chinese{false};
inline bool json = false;
inline bool bordered = false;
inline QString tr(const char *en, const char *zh) {
    return QString::fromUtf8(chinese ? zh : en);
}
[[noreturn]] inline void fail(int code, QString message) { throw Failure{code, message}; }
inline void send(FILE *out, const QByteArray &bytes) {
    std::fwrite(bytes.constData(), 1, size_t(bytes.size()), out);
    std::fflush(out);
}
inline QByteArray encode(const Map &map) {
    return QJsonDocument(QJsonObject::fromVariantMap(map)).toJson(QJsonDocument::Compact) + '\n';
}
void print(const Map &result, const QString &text);
inline Map readConfig(const QString &file) {
    QFile f(path(file));
    if (!f.exists()) return {};
    if (!f.open(QIODevice::ReadOnly)) fail(1, f.errorString());
    const auto doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) fail(1, tr("Invalid JSON in ", "无法解析配置文件 ") + file);
    return doc.object().toVariantMap();
}
inline List models() {
    const auto config = readConfig("config/models.json");
    if (config.contains("models") && config.value("models").typeId() != QMetaType::QVariantList)
        fail(1, tr("Invalid model index", "模型索引损坏"));
    return config.value("models").toList();
}
inline QString name(const Map &m) {
    auto title = m.value("family").toString();
    if (title.isEmpty()) title = m.value("repo").toString();
    return title.isEmpty() ? idOf(m) : title;
}
inline Map summary(const Map &m) {
    Map out;
    for (auto key : {"id","family","repo","alias","quant","revision","bytes","parts","editionLabel","editionFlags"})
        if (m.contains(key)) out[key] = m.value(key);
    out["name"] = name(m);
    const auto repo = m.value("repo").toString();
    out["author"] = safeRepo(repo) ? repo.section('/', 0, 0) : m.value("author").toString();
    return out;
}
int cells(QStringView cluster);
QString streamReply(const Map &info, const QJsonArray &messages,
                    const std::function<void(const QString &)> &emitToken,
                    const std::function<bool()> &abort);
Map tuiEngine(QString action,QString id,QString route,Map reviewed);
Map tuiCatalog(const QString &query, bool versions, const QString &route, bool images);
void interactiveChat(const Map &info);
Map launchInstance(Map request, bool allowOverBudget);
void table(const List &rows, const QStringList &keys);
}

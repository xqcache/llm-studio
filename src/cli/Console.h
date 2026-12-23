#pragma once
#include "core/Data.h"
#include <cstdio>

namespace Cli {
using namespace Data;
struct Failure {
    int code;
    QString message;
};
inline bool chinese = false;
inline bool json = false;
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
inline void print(const Map &result, const QString &text) {
    send(stdout, json ? encode(result) : text.toUtf8() + '\n');
}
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
    return out;
}
inline void table(const List &rows, const QStringList &keys) {
    QStringList lines{keys.join('\t')};
    for (const auto &v : rows) {
        const auto row = v.toMap();
        QStringList cells;
        for (const auto &key : keys) {
            auto field = row.value(key).toString();
            field.remove(QRegularExpression("[\\x00-\\x1f\\x7f]"));
            cells << (field.isEmpty() ? "-" : field);
        }
        lines << cells.join('\t');
    }
    print({{"items", rows}}, lines.join('\n'));
}
}

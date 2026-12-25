#pragma once
#include <QLocale>
#include <QStringList>

namespace Language {
inline const QStringList modes{"auto", "zh-CN", "en-US"};

inline QString mode(const QString &value) {
    return modes.contains(value) ? value : QStringLiteral("auto");
}

inline bool chinese(const QString &value = {}) {
    if (value == "zh-CN") return true;
    if (value == "en-US") return false;
    return QLocale::system().language() == QLocale::Chinese;
}
} // namespace Language

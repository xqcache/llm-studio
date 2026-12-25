#pragma once
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTranslator>

// Source text is Simplified Chinese. Only use this catalog for interface
// messages. Model identifiers, prompts, transcripts and logs stay verbatim.
class EnglishMessages : public QTranslator {
    QJsonObject catalog;
    // Some status signals already contain formatted arguments. Match only
    // complete catalog templates, keeping captured values verbatim.
    struct Pattern {
        QRegularExpression source;
        QString target;
    };
    QList<Pattern> patterns;
public:
    QString status(const QString &text) const {
        if (text.isEmpty()) return text;
        if (catalog.contains(text)) return catalog.value(text).toString();
        for (const auto &pattern : patterns) {
            const auto match = pattern.source.match(text);
            if (!match.hasMatch()) continue;
            auto result = pattern.target;
            for (int i = 1; i <= match.lastCapturedIndex(); ++i)
                result.replace("%" + QString::number(i), match.captured(i));
            return result;
        }
        if (text.contains(" · ")) {
            auto parts = text.split(" · ");
            for (auto &part : parts) part = status(part);
            return parts.join(" · ");
        }
        return text;
    }

    EnglishMessages() {
        QFile file(":/resources/i18n/en-US.json");
        if (file.open(QIODevice::ReadOnly))
            catalog = QJsonDocument::fromJson(file.readAll()).object();
        if (catalog.isEmpty()) qWarning("Missing English interface catalog");
        const QRegularExpression slot("%[1-9]");
        for (auto it = catalog.constBegin(); it != catalog.constEnd(); ++it) {
            const QString key = it.key();
            if (!key.contains(slot)) continue;
            auto pieces = key.split(slot);
            for (auto &piece : pieces) piece = QRegularExpression::escape(piece);
            const auto expression = QRegularExpression::anchoredPattern(pieces.join("(.+?)"));
            patterns.append(Pattern{QRegularExpression(expression), it.value().toString()});
        }
    }

    bool isEmpty() const override { return catalog.isEmpty(); }
    QString translate(const char *context, const char *source, const char *, int) const override {
        const QString text = QString::fromUtf8(source);
        if (qstrcmp(context, "Status") == 0) return status(text);
        return catalog.value(text).toString();
    }
};

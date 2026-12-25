#pragma once
#include "Studio.h"
#include "core/EnglishMessages.h"
#include "core/Language.h"
#include <QQmlEngine>

class UiLanguage final : public EnglishMessages {
    bool enabled = false;
    QQmlEngine &engine;

    void apply(const QString &mode) {
        const bool english = !Language::chinese(mode);
        if (english == enabled) return;
        enabled = english;
        if (enabled) QCoreApplication::installTranslator(this);
        else QCoreApplication::removeTranslator(this);
        engine.retranslate();
    }

public:
    UiLanguage(Studio &studio, QQmlEngine &engine) : engine(engine) {
        connect(&studio, &Studio::changed, this, [this, &studio] { apply(studio.language()); });
        apply(studio.language());
    }
};

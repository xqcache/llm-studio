#pragma once
#include "Console.h"

namespace Cli {
struct ModelSelector {
    QString text;
    bool byAlias = false;
};
ModelSelector takeSelector(QStringList &args);
Map modelLocation(const Map &model);
void changeAlias(QStringList args);

class ModelNames {
public:
    ModelNames();
    QString alias(const Map &model) const;
    Map resolve(const List &entries, const ModelSelector &selector,
                const QString &quant = {}, bool allowMissing = false) const;

private:
    Map overrides;
};
Map localSummary(const Map &model, const ModelNames &names);
} // namespace Cli

#pragma once
#include <QStringList>
namespace Cli {
bool modelCommand(const QString &name);
QString usageHelp(QStringList args);
bool showHelp(QStringList args);
int service(QStringList args);
int catalog(QStringList args);
QString prepareRun(const QString &input, const QString &engine, QStringList options, int &context, bool registered);
void ensureDaemon();
void confirm(const QString &plan);
int engines(QStringList args, const QString &preface = {}, bool quiet = false);
}

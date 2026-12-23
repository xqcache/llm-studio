#pragma once
#include <QStringList>
namespace Cli {
int service(QStringList args);
int catalog(QStringList args);
void ensureDaemon();
}

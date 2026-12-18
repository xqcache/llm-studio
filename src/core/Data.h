#pragma once
#include <QtCore>
#include <QNetworkAccessManager>
#include <QNetworkProxy>

namespace Data {
using Map = QVariantMap;
using List = QVariantList;
QString home();
QString defaultHome();
QString savedHome();
bool homeOverridden();
bool initializeHome();
bool saveHome(const QString &folder);
QString path(const QString &relative);
Map read(const QString &name);
bool write(const QString &name, const Map &m);
QString sha(const QString &path);
QString digest(const QString &value);
bool safe(const QString &relative);
bool safeRepo(const QString &repo);
bool under(const QString &dir, const QString &part);
Map settings();
Map profile(const Map &m);
inline bool isXiaomiOcr(const Map &m) { return m.value("family") == "Xiaomi-OCR-0"; }
QString family(const QString &repo);
List parse(const Map &metadata);
List localVariants(const QString &repo, const List &files);
QString idOf(const Map &m);
bool validProfile(const Map &p);
QNetworkProxy systemProxy(const QUrl &url);
enum class Source { Models, Tools };
bool configureNetwork(QNetworkAccessManager &net, Source source, const QUrl &url);
class Guard {
#ifdef Q_OS_WIN
    QLockFile lock;
#else
    QFile f;
#endif

  public:
    Guard();
    ~Guard();
    bool locked = false;
};
} // namespace Data

// Real IPC and SQLite, a four-byte placeholder and the loopback echo worker only.
#include "engine/DaemonSession.h"
#include "core/History.h"
using namespace Data;

#define CHECK(expr) do { if (!(expr)) { qCritical() << __LINE__ << #expr; return 1; } } while (0)

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
#ifdef Q_OS_WIN
    QTemporaryDir tmp;
    const auto binary = QStringLiteral("engines/llama.cpp/llama-server.exe");
#else
    QTemporaryDir tmp("/tmp/isle-XXXXXX");
    const auto binary = QStringLiteral("engines/llama.cpp/llama-server");
#endif
    CHECK(tmp.isValid());
    CHECK(qputenv("MODELISLE_HOME",tmp.path().toUtf8()));
    CHECK(initializeHome(true) && home()==tmp.path());
    for (const auto &dir : workspaceDirectories()) CHECK(QDir().mkpath(path(dir)));
    CHECK(QDir().mkpath(path("engines/llama.cpp")));
    CHECK(QFile::copy(app.arguments().at(1),path(binary)));
    QFile f(path("models/sample.gguf"));
    CHECK(f.open(QIODevice::WriteOnly) && f.write("test")==4);
    f.close();
    Map part{{"role","weight"},{"path","sample.gguf"},{"size",4}};
    Map item{{"id","sample"},{"alias","fixture"},{"files",List{part}}};
    CHECK(write("config/models.json",{{"models",List{item}}}));
    DaemonSession session;
    QObject::connect(&session,&DaemonSession::notice,[](const QString &s){ qWarning()<<s; });
    auto wait = [&](auto done) {
        QDeadlineTimer limit(12500);
        for (int i=0;!limit.hasExpired();++i) {
            app.processEvents();
            if (done()) return true;
            if (i%10==0) session.refresh();
            QThread::msleep(20);
        }
        return false;
    };
    CHECK(session.available());
    session.refresh();
    CHECK(Ipc::call({{"op","status"}}).value("code").toInt()==4);
    session.serve("sample","llama",4096);
    CHECK(wait([&]{ return session.instances().value(0).toMap().value("state")=="ready"; }));
    auto info=session.instances().first().toMap();
    const auto gen=info["generation"].toString();
    CHECK(!gen.isEmpty() && session.select(gen));
    CHECK(!session.select("wrong"));
    CHECK(Ipc::call({{"op","stop"},{"id",idOf(info)},{"generation","stale"}}).value("code").toInt()==3);
    CHECK(session.send("hello",QUrl()));
    CHECK(!session.select(""));
    CHECK(wait([&]{ return !session.generating(); }));
    CHECK(session.property("answer").toString()=="hello");
    CHECK(!History::chats("llama",Ipc::archiveKey(info)).isEmpty());
    session.stopInstance(gen);
    CHECK(wait([&]{ return session.instances().isEmpty() && !session.property("ready").toBool(); }));
    CHECK(!session.send("after stop",QUrl()));
    CHECK(session.select(""));
    CHECK(!Ipc::call({{"op","shutdown"}}).contains("error"));
    CHECK(wait([&]{ return !QFile::exists(path("run/llmsd.lock")); }));
    History::closeForMove();
    return 0;
}

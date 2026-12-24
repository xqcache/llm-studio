// Real IPC and SQLite, a four-byte placeholder and the loopback echo worker only.
#include "engine/DaemonSession.h"
#include "engine/DesktopDownloads.h"
#include "engine/Registry.h"

class DownloadTest {
  public:
    static void select(Library &library, const Data::Map &model, const QString &route) {
        library.options = {model};
        library.install(0,false,0,false,route);
    }
};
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
    CHECK(info["modelId"]=="sample" && info["port"].toInt()>0 && info["weightBytes"].toInt()==4);
#ifdef Q_OS_MACOS
    CHECK(info["residentBytes"].toLongLong()>0);
#endif
    const auto gen=info["generation"].toString();
    CHECK(!gen.isEmpty() && session.select(gen));
    CHECK(Ipc::call({{"op","start"},{"engine","unknown"},{"modelId","sample"}}).value("code").toInt()==4);
    CHECK(Ipc::call({{"op","start"},{"modelId","missing"}}).value("code").toInt()==4);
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
    // No external traffic: the loopback fixture accepts CONNECT but never
    // forwards it. Complete the synthetic part ourselves while paused.
    QTcpServer sink;
    sink.setProxy(QNetworkProxy::NoProxy);
    CHECK(sink.listen(QHostAddress::LocalHost,0));
    const auto route = "http://127.0.0.1:"+QString::number(sink.serverPort());
    const QString repo="fixture/example-GGUF", rev(40,'1'), filename="example.Q4_K_M.gguf";
    const auto url = Registry::modelEndpoint+repo+"/resolve/"+rev+"/"+filename;
    const auto sha = digest("test");
    Map blob{{"rfilename",filename},{"size",4},{"lfs",Map{{"sha256",sha}}}};
    auto selected = parse({{"id",repo},{"sha",rev},{"siblings",List{blob}}}).value(0).toMap();
    auto id = idOf(selected);
    CHECK(!id.isEmpty());
    auto command = [&](const QString &action) {
        return Ipc::call({{"op","download"},{"action",action},{"id",id}});
    };
    QLockFile window(path("run/desktop.lock"));
    CHECK(window.tryLock());
    {
        Library catalog(nullptr,true);
        DesktopDownloads client(catalog);
        DownloadTest::select(catalog,selected,route);
        CHECK(catalog.submitting());
        CHECK(wait([&]{return sink.hasPendingConnections() && catalog.transfer.contains(id);}));
        CHECK(command("status").value("phase")=="下载中");
        catalog.transfer.tasks().first().value<Transfer *>()->pause();
        CHECK(wait([&]{return !catalog.submitting() && command("status").value("phase")=="已暂停";}));
        CHECK(command("resume").value("phase")=="下载中");
    }
    CHECK(command("status").value("phase")=="下载中");
    {
        Library reopened(nullptr,true);
        DesktopDownloads client(reopened);
        CHECK(wait([&]{return reopened.transfer.contains(id);}));
        CHECK(command("pause").value("phase")=="已暂停");
        auto *task = reopened.transfer.tasks().first().value<Transfer *>();
        CHECK(wait([&]{return task->status().value("phase")=="已暂停";}));
        QFile partFile(path("cache/downloads/"+digest(url)+".part"));
        CHECK(partFile.open(QIODevice::WriteOnly) && partFile.write("test")==4);
        partFile.close();
        task->resume();
        CHECK(wait([&]{return !reopened.transfer.busy() && !reopened.find(id).isEmpty();}));
        CHECK(command("status").value("phase")=="completed");
        CHECK(reopened.find("sample")==item);
        CHECK(Data::sha(path("models/"+repo+"/"+filename))==sha);
        CHECK(QFile::remove(path("models/"+repo+"/"+filename)));
        CHECK(write("config/models.json",{{"models",List{item}}}));
        CHECK(wait([&]{return reopened.find(id).isEmpty();}));
    }
    // Inverse direction: a CLI-style pull appears in the desktop queue.
    CHECK(!Ipc::call({{"op","download"},{"action","pull"},{"model",selected},{"proxy",route}}).contains("error"));
    {
        Library viewer(nullptr,true);
        DesktopDownloads client(viewer);
        CHECK(wait([&]{return viewer.transfer.contains(id);}));
        viewer.transfer.tasks().first().value<Transfer *>()->cancel();
        CHECK(wait([&]{return !viewer.submitting() && !viewer.transfer.busy();}));
        CHECK(command("list").value("items").toList().isEmpty());
    }
    CHECK(!Ipc::call({{"op","shutdown"}}).contains("error"));
    CHECK(wait([&]{ return !QFile::exists(path("run/llmsd.lock")); }));
    History::closeForMove();
    return 0;
}

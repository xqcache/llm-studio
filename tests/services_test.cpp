// Real IPC and SQLite, a four-byte placeholder and the loopback echo worker only.
#include "engine/DaemonSession.h"
#include "daemon/LaunchMemory.h"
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
#ifdef Q_OS_MACOS
    QTemporaryDir user("/tmp/isle-login-XXXXXX");
    CHECK(user.isValid());
    CHECK(qputenv("HOME",user.path().toUtf8()) && qputenv("CFFIXED_USER_HOME",user.path().toUtf8()));
#endif
    QCoreApplication app(argc,argv);
    {
        constexpr qint64 GiB=1LL<<30;
        const Match::Device memory{36};
        const qint64 weights=328*GiB/10;
        CHECK(LaunchMemory::check(memory,"first",26*GiB,0,{}).isEmpty());
        const auto warning=LaunchMemory::check(memory,"first",weights,0,{});
        const auto ack=warning.value("memoryConfirmation").toString();
        CHECK(!ack.isEmpty() && warning.value("code")==5);
        CHECK(LaunchMemory::describe(warning,true).contains("建议预算 26.8"));
        CHECK(LaunchMemory::describe(warning,true).contains("权重合计 32.8"));
        CHECK(LaunchMemory::check(memory,"first",weights,0,ack).isEmpty());
        CHECK(LaunchMemory::check(memory,"second",weights,0,ack).value("code")==5);
        CHECK(LaunchMemory::check(memory,"first",weights,GiB,ack).value("code")==5);
        const auto blocked=LaunchMemory::check(memory,"first",weights,4*GiB,ack);
        CHECK(blocked.value("code")==3 && !blocked.contains("memoryConfirmation"));
        CHECK(LaunchMemory::check({},"first",weights,0,{}).value("code")==5);
    }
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
    Map item{{"id","sample"},{"family","Example"},{"alias","fixture"},{"files",List{part}}};
    CHECK(write("config/models.json",{{"models",List{item}}}));
    // Persist a desktop profile and ensure per-launch overrides do not modify it.
    QTcpServer preferred;
    preferred.setProxy(QNetworkProxy::NoProxy);
    CHECK(preferred.listen(QHostAddress::LocalHost,0));
    const int port=preferred.serverPort();
    preferred.close();
#ifdef Q_OS_WIN
    QFile config(home()+"/config/windows-inference.json");
    CHECK(config.open(QIODevice::WriteOnly));
    const Map saved{{"llama-sample",Map{{"context",8192},{"temperature","0.25"},
                      {"apiBase","http://127.0.0.1:"+QString::number(port)+"/v1"}}}};
    CHECK(config.write(QJsonDocument::fromVariant(saved).toJson())>0);
    config.close();
#else
    CHECK(QDir().mkpath(path("config/profiles/llama")));
    CHECK(write("config/profiles/llama/sample.json",{{"maxContext","8K"},{"temperature","0.25"},{"port",port}}));
#endif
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
#ifdef Q_OS_MACOS
    // Exercise registration only when the entire login directory is synthetic.
    CHECK(QFileInfo(QDir::homePath())==QFileInfo(user.path()));
    {
        CHECK(!session.loginEnabled());
        session.setLoginEnabled(true);
        CHECK(session.loginEnabled());
        QFile plist(QDir::homePath()+"/Library/LaunchAgents/app.modelisle.daemon.plist");
        CHECK(plist.open(QIODevice::ReadOnly));
        QXmlStreamReader xml(&plist);
        QStringList strings;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement() && xml.name()==QStringLiteral("string")) strings<<xml.readElementText();
        }
        CHECK(!xml.hasError() && strings.contains(home()) && strings.join(" ").contains("modelisled"));
        session.setLoginEnabled(false);
        CHECK(!session.loginEnabled());
    }
#endif
    session.refresh();
    CHECK(Ipc::call({{"op","status"}}).value("code").toInt()==4);
    session.serve("sample","llama",4096);
    CHECK(wait([&]{ return session.instances().value(0).toMap().value("state")=="ready"; }));
    auto info=session.instances().first().toMap();
    CHECK(info["modelId"]=="sample" && info["port"].toInt()>0 && info["weightBytes"].toInt()==4);
#ifdef Q_OS_MACOS
    CHECK(info["residentBytes"].toLongLong()>0);
#endif
    CHECK(info["port"].toInt()==port && info["context"].toInt()==4096 && info["temperature"]=="0.25");
    CHECK(wait([&]{return session.instances().value(0).toMap().value("outputTokens").toInt()==24;}));
    const auto other=Ipc::call({{"op","start"},{"engine","llama"},{"modelId","sample"}});
    CHECK(other.value("context").toInt()==8192 && other.value("port").toInt()!=port);
    CHECK(other.value("sessionId")!=info["sessionId"]);
    CHECK(wait([&]{
        if (session.instances().size()!=2) return false;
        for (const auto &row : session.instances())
            if (row.toMap().value("outputTokens").toInt()!=24 || !row.toMap().value("partialEnergy").toBool()) return false;
        return true;
    }));
    Map hours;
    qint64 revision=-1;
    CHECK(History::usage("llama",hours,revision));
    int total=0;
    for (const auto &hour : hours) total+=hour.toList().value(1).toInt();
    CHECK(total==48);
    session.stopInstance(other.value("generation").toString());
    CHECK(wait([&]{return session.instances().size()==1 && idOf(session.instances().first().toMap())==idOf(info);}));
    const auto gen=info["generation"].toString();
    CHECK(!gen.isEmpty() && session.select(gen));
    CHECK(Ipc::call({{"op","start"},{"engine","unknown"},{"modelId","sample"}}).value("code").toInt()==4);
    CHECK(Ipc::call({{"op","start"},{"modelId","missing"}}).value("code").toInt()==4);
    auto missing=item;
    missing["id"]="incomplete";
    missing["files"]=List{Map{{"role","weight"},{"path","absent.gguf"},{"size",4}}};
    CHECK(write("config/models.json",{{"models",List{item,missing}}}));
    CHECK(Ipc::call({{"op","start"},{"modelId","incomplete"}}).value("code").toInt()==4);
    CHECK(write("config/models.json",{{"models",List{item}}}));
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
#ifdef Q_OS_MACOS
    CHECK(QDir().mkpath(path("engines/splash/python/bin")));
    CHECK(QDir().mkpath(path("engines/splash/install")));
    CHECK(QFile::link(QStandardPaths::findExecutable("python3"),path("engines/splash/python/bin/python3")));
    QFile launcher(path("engines/splash/install/launcher.py"));
    CHECK(launcher.open(QIODevice::WriteOnly));
    launcher.write(R"PY(import sys, os, json, http.server
def parse_args(args):
    assert args[args.index("--max-context")+1]=="8K"
    assert args[args.index("--model")+1]=="fixture"
    assert "--offline" in args and "--language-only" in args
if __name__ == "__main__":
    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            assert self.path == "/status"
            self.send_response(200)
            self.end_headers()
            self.wfile.write(json.dumps(dict(ready=True,instance=dict(pid=os.getpid()),
                metrics=dict(prefill_input_tokens=5,decode_output_tokens=9))).encode())
    http.server.HTTPServer(("127.0.0.1",int(sys.argv[sys.argv.index("--port")+1])),Handler).serve_forever()
)PY");
    launcher.close();
    auto options=profile(item);
    // The previous HTTP server may still own TIME_WAIT connections on macOS.
    CHECK(preferred.listen(QHostAddress::LocalHost,0));
    options["port"]=preferred.serverPort();
    preferred.close();
    CHECK(write("config/profiles/sample.json",options));
    session.serve("sample","splash",8192);
    if (!wait([&]{return session.instances().value(0).toMap().value("outputTokens").toInt()==9;})) {
        const auto row=session.instances().value(0).toMap();
        qCritical()<<"Synthetic worker state"<<row.value("state")<<row.value("outputTokens");
        QFile log(path("run/logs/"+idOf(row)+".log"));
        if (log.open(QIODevice::ReadOnly)) qCritical().noquote()<<log.read(1024).replace(home().toUtf8(),"<fixture>");
        return 1;
    }
    CHECK(profile(item)==options);
    const auto splash=session.instances().first().toMap();
    CHECK(splash["engine"]=="splash" && splash["context"].toInt()==8192);
    CHECK(session.select(splash["generation"].toString()));
    session.stopInstance(splash["generation"].toString());
    CHECK(wait([&]{return session.instances().isEmpty() && session.selection().isEmpty();}));
#endif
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

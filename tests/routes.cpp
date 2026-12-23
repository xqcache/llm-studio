#include "network/Transfer.h"
#include "network/ToolNetwork.h"
#include <cstdio>

using namespace Data;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #x); return 1; } } while (false)

// Neither listener forwards requests. Only four synthetic bytes are ever served.
struct Fixture {
    QTcpServer listener;
    QList<QByteArray> requests;
    bool listen() {
        listener.setProxy(QNetworkProxy::NoProxy);
        QObject::connect(&listener,&QTcpServer::newConnection,&listener,[this] {
            auto *s = listener.nextPendingConnection();
            QObject::connect(s,&QTcpSocket::readyRead,s,[this,s] {
                if (!s->peek(8192).contains("\r\n\r\n")) return;
                requests << s->readAll();
                if (requests.last().toLower().contains("range: bytes=2-"))
                    s->write("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 2-3/4\r\nContent-Length: 2\r\nConnection: close\r\n\r\nst");
                else
                    s->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\ntest");
                s->disconnectFromHost();
            });
        });
        return listener.listen(QHostAddress::LocalHost,0);
    }
};

int main(int argc, char **argv) {
    QCoreApplication app(argc,argv);
    QTemporaryDir root;
    CHECK(root.isValid());
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,root.path());
    qunsetenv("LLM_STUDIO_HOME");
    QSettings settingsFile(QSettings::IniFormat,QSettings::UserScope,"Local","LLM Studio");
    settingsFile.setValue("workspace/root",root.filePath("missing"));
    settingsFile.sync();
    CHECK(!initializeHome(true));
    CHECK(!qEnvironmentVariableIsSet("LLM_STUDIO_HOME"));
    CHECK(qputenv("LLM_STUDIO_HOME",root.path().toUtf8()));
    CHECK(initializeHome(true));
    CHECK(QDir().mkpath(path("cache/downloads")));
    CHECK(QDir().mkpath(QFileInfo(path("config/settings.json")).absolutePath()));
    Fixture origin, proxy;
    CHECK(origin.listen() && proxy.listen());
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",proxy.listener.serverPort()));
    Transfer model;
    auto fetch = [&](const QString &name, bool viaProxy, QVariant overrideValue = {}, bool resume = false) {
        const auto url = (viaProxy ? QString("http://fixture.invalid/") :
                         QString("http://127.0.0.1:%1/").arg(origin.listener.serverPort())) + name;
        Map job{{"id",name},{"picture",name=="image"}};
        if (overrideValue.isValid()) job["downloadProxyOverride"]=overrideValue;
        const auto part = path("cache/downloads/"+digest(url)+".part");
        if (resume) {
            QFile partial(part);
            if (!partial.open(QIODevice::WriteOnly) || partial.write("te")!=2) return false;
        }
        QEventLoop loop;
        bool validated = false;
        QObject::connect(&model,&Transfer::validated,&loop,[&] { validated=true; loop.quit(); });
        QObject::connect(&model,&Transfer::message,&loop,[&] { loop.quit(); });
        QTimer::singleShot(4000,&loop,&QEventLoop::quit);
        model.begin(job,{Map{{"url",url},{"size",4},{"sha256",digest("test")}}});
        loop.exec();
        if (!validated) {
            qWarning() << model.status();
            return false;
        }
        model.complete(true);
        return true;
    };
    CHECK(fetch("fresh",false));
    CHECK(write("config/settings.json",{{"modelDownloadProxy",false}}));
    CHECK(fetch("direct",false,{},true));
    CHECK(origin.requests.last().toLower().contains("range: bytes=2-"));
    CHECK(fetch("proxy",true,true));
    CHECK(!modelProxy(settings()));
    CHECK(fetch("image",false));
    CHECK(write("config/settings.json",{{"modelDownloadProxy",true}}));
    CHECK(fetch("saved",true));
    CHECK(fetch("override",false,false));
    CHECK(origin.requests.size()==4 && proxy.requests.size()==2);
    CHECK(proxy.requests.first().startsWith("GET http://fixture.invalid/proxy "));
#ifdef Q_OS_WIN
    QNetworkAccessManager tools;
    ToolNetwork::configure(tools);
    CHECK(tools.proxyFactory());
    CHECK(tools.proxyFactory()->queryProxy(QNetworkProxyQuery(QUrl("http://127.0.0.1/"))).first().type()==QNetworkProxy::NoProxy);
#endif
    return 0;
}

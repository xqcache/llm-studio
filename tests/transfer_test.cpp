#include "models/Library.h"
#include "models/DraftFiles.h"
#include "engine/Registry.h"
#include <QtTest>
using namespace Data;
class DownloadTest : public QObject {
    Q_OBJECT
  private slots:
    void rankingCache() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        List rows;
        ModelCards cards;
        Discovery feed(false, rows, cards);
        feed.endpoint = QString("http://127.0.0.1:%1/api/models").arg(server.serverPort());
        feed.network.setProxy(QNetworkProxy::NoProxy);
        int requests = 0;
        QPointer<QTcpSocket> delayed;
        const auto respond = [](QTcpSocket *s, QByteArray name) {
            const QByteArray body = "[{\"id\":\"demo/" + name + "-GGUF\"}]";
            s->write("HTTP/1.1 200 OK\r\nConnection: close\r\n"
                     "Link: <https://example.org/api/models?cursor=page2>; rel=\"next\"\r\n"
                     "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
            s->disconnectFromHost();
        };
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            while (server.hasPendingConnections()) {
                auto *s = server.nextPendingConnection();
                connect(s, &QTcpSocket::readyRead, s, [&, s] {
                    if (!s->canReadLine() || s->property("handled").toBool()) return;
                    s->setProperty("handled", true);
                    auto request = s->readLine();
                    s->readAll();
                    ++requests;
                    if (request.contains("sort=lastModified")) delayed = s;
                    else if (request.contains("cursor=page2")) respond(s, "more");
                    else respond(s, requests == 1 ? "first" : "refreshed");
                });
            }
        });
        feed.ensure();
        QTRY_VERIFY(!feed.loading());
        QCOMPARE(requests, 1);
        QVERIFY(feed.more());
        rows[0] = Map{{"repo","demo/first-GGUF"}, {"checked",true}};
        feed.selectOrder(true);
        QTRY_VERIFY(delayed);
        for (int i = 0; i < 5; ++i) {
            feed.selectOrder(false);
            QVERIFY(!feed.loading() && rows.first().toMap()["checked"].toBool());
            feed.selectOrder(true);
            QVERIFY(feed.loading() && rows.isEmpty());
        }
        feed.selectOrder(false);
        respond(delayed, "recent");
        QTRY_VERIFY(!feed.rankings[1].pending);
        QCOMPARE(rows.first().toMap()["repo"].toString(), "demo/first-GGUF");
        feed.next();
        QTRY_VERIFY(!feed.loading());
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.last().toMap()["repo"].toString(), "demo/more-GGUF");
        QVERIFY(!feed.more());
        for (int i = 0; i < 5; ++i) {
            feed.selectOrder(true);
            QVERIFY(!feed.loading() && feed.more());
            QCOMPARE(rows.first().toMap()["repo"].toString(), "demo/recent-GGUF");
            feed.selectOrder(false);
            QVERIFY(!feed.loading() && !feed.more());
            QCOMPARE(rows.size(), 2);
        }
        QCOMPARE(requests, 3);
        feed.leave();
        rows = {Map{{"repo","other/search"}}};
        feed.selectOrder(false);
        QCOMPARE(rows.size(), 2);
        feed.refresh();
        feed.refresh();
        QCOMPARE(rows.size(), 2);
        QTRY_VERIFY(!feed.loading());
        QCOMPARE(requests, 4);
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().toMap()["repo"].toString(), "demo/refreshed-GGUF");
        feed.selectOrder(true);
        QVERIFY(!feed.loading());
        QCOMPARE(rows.first().toMap()["repo"].toString(), "demo/recent-GGUF");
    }
    void filteredPages() {
        for (bool images : {false, true}) {
            QTcpServer server;
            QVERIFY(server.listen(QHostAddress::LocalHost, 0));
            List rows;
            ModelCards cards;
            Discovery feed(images, rows, cards);
            feed.endpoint = QString("http://127.0.0.1:%1/api/models").arg(server.serverPort());
            feed.network.setProxy(QNetworkProxy::NoProxy);
            int requests = 0;
            connect(&server, &QTcpServer::newConnection, &server, [&] {
                while (server.hasPendingConnections()) {
                    auto *s = server.nextPendingConnection();
                    connect(s, &QTcpSocket::readyRead, s, [&, s] {
                        if (!s->canReadLine() || s->property("handled").toBool()) return;
                        s->setProperty("handled", true);
                        const auto line = s->readLine();
                        s->readAll();
                        if (requests) QVERIFY(line.contains("cursor=" + QByteArray::number(requests)));
                        ++requests;
                        // One match per page. Page three repeats the previous page.
                        const int page = requests == 3 ? 2 : requests;
                        QJsonArray models;
                        for (int i = 0; i < 24; ++i)
                            models.append(QJsonObject{{"id", QString("demo/m%1-%2-GGUF").arg(page).arg(i)
                                + (i ? "" : "-uncensored")}});
                        auto body = QJsonDocument(models).toJson();
                        s->write("HTTP/1.1 200 OK\r\nConnection: close\r\nLink: <https://example.org/?cursor="
                                 + QByteArray::number(requests) + ">; rel=next\r\nContent-Length: "
                                 + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                        s->disconnectFromHost();
                    });
                }
            });
            feed.ensure();
            QTRY_VERIFY(!feed.loading());
            feed.setFilter({}, 1);
            QCOMPARE(feed.rowCount(), 1);
            QVERIFY(!feed.loading());
            QCOMPARE(requests, 1);
            QSignalSpy reset(&feed, &QAbstractItemModel::modelReset);
            QSignalSpy inserted(&feed, &QAbstractItemModel::rowsInserted);
            feed.setScrolling(true);
            auto late = rows.at(1).toMap();
            late["marker"] = "模型说明 · uncensored";
            rows[1] = late;
            feed.syncResults();
            QCOMPARE(feed.rowCount(), 1);
            feed.next(8);
            feed.next(8);
            QTRY_VERIFY(!feed.loading());
            QCOMPARE(requests, 10);
            QCOMPARE(feed.rowCount(), 9);
            QCOMPARE(feed.totalCount(), 216);
            QCOMPARE(inserted.size(), 8);
            QCOMPARE(feed.scopedCount(), 216);
            feed.setScrolling(false);
            QCOMPARE(feed.rowCount(), 10);
            QCOMPARE(inserted.size(), 9);
            QCOMPARE(feed.candidates().at(1).toMap(), late);
            QCOMPARE(reset.size(), 0);
            QVERIFY(feed.more());
            feed.setFilter("absent", 1);
            feed.next(8);
            QTRY_VERIFY(!feed.loading());
            QCOMPARE(requests, 15);
            QCOMPARE(feed.rowCount(), 0);
            QVERIFY(feed.more());
            feed.next(8);
            QVERIFY(feed.loading());
            feed.setFilter({}, 0);
            QVERIFY(!feed.loading() && feed.more() && feed.error().isEmpty());
        }
    }
    void entireModelCardSearch() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        ModelCards cards;
        cards.endpoint = QString("http://127.0.0.1:%1/").arg(server.serverPort());
        List results;
        for (int i = 0; i < 55; ++i)
            results << Map{{"repo", QString("demo/art%1").arg(i)}};
        results << Map{{"repo", "other/art55"}};
        QHash<QString,int> requests;
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            while (server.hasPendingConnections()) {
                auto *s = server.nextPendingConnection();
                connect(s, &QTcpSocket::readyRead, s, [&, s] {
                    if (!s->canReadLine()) return;
                    auto path = QString::fromLatin1(s->readLine()).section('/', 2, 2);
                    s->readAll();
                    ++requests[path];
                    QByteArray status = "200 OK";
                    if (path == "art0" && requests[path] == 1)
                        status = "429 Too Many Requests\r\nRetry-After: 1";
                    if (path == "art1")
                        status = "403 Forbidden";
                    auto body = QByteArray(path == "art54" ? "uncensored" : "ordinary");
                    s->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: " +
                             QByteArray::number(body.size()) + "\r\n\r\n" + body);
                    s->disconnectFromHost();
                });
            }
        });
        bool paused = false;
        const auto notify = [&] { paused |= cards.coolingDown(); };
        const auto tail = results.mid(7);
        results.resize(7);
        cards.start(results, "demo", false, notify);
        const auto jobs = cards.jobs;
        results += tail;
        cards.start(results, "demo", false, notify);
        QVERIFY(!jobs.isEmpty() && jobs == cards.jobs);
        QTRY_VERIFY_WITH_TIMEOUT(!cards.busy(), 10000);
        QVERIFY(paused);
        QCOMPARE(requests.size(), 55);
        QCOMPARE(requests["art0"], 2);
        QVERIFY(results.at(0).toMap().value("checked").toBool());
        QVERIFY(results.at(1).toMap().value("failed").toBool());
        QVERIFY(results.at(54).toMap().value("marker").toString().contains("uncensored"));
        QVERIFY(!results.last().toMap().contains("checked"));
    }
    void parallelModelCards() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        ModelCards cards;
        cards.endpoint = QString("http://127.0.0.1:%1/").arg(server.serverPort());
        List results;
        for (int i = 0; i < 7; ++i) {
            Map item{{"repo", QString("demo/art%1").arg(i)}};
            cards.annotate(item, {{"sha", "rev1"}});
            results << item;
        }
        int updates = 0;
        cards.start(results, {}, false, [&] { ++updates; });
        // Keep all responses pending until six separate requests reach the server.
        QList<QTcpSocket *> sockets;
        for (int i = 0; i < 6; ++i) {
            QTRY_VERIFY(server.hasPendingConnections());
            auto *socket = server.nextPendingConnection();
            QTRY_VERIFY(socket->canReadLine());
            sockets << socket;
        }
        QCOMPARE(cards.jobs.size(), 6);
        QCOMPARE(cards.queue.size(), 1);
        for (auto *socket : sockets) {
            auto request = socket->readLine();
            const QByteArray body = request.contains("/art0/") ? "uncensored" : "ordinary";
            socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                          QByteArray::number(body.size()) + "\r\n\r\n" + body);
            socket->disconnectFromHost();
        }
        QTRY_VERIFY(server.hasPendingConnections());
        auto *last = server.nextPendingConnection();
        QTRY_VERIFY(last->canReadLine());
        last->write("HTTP/1.1 503 Unavailable\r\nContent-Length: 0\r\n\r\n");
        QTRY_VERIFY(!cards.busy());
        QVERIFY(updates > 0);
        QVERIFY(results.last().toMap()["failed"].toBool());
        auto cached = [&](int i, QString revision) {
            Map item{{"repo", QString("demo/art%1").arg(i)}};
            cards.annotate(item, {{"sha", revision}});
            return item;
        };
        QVERIFY(cached(0, "rev1")["marker"].toString().contains("uncensored"));
        QVERIFY(cached(1, "rev1")["checked"].toBool());
        QVERIFY(!cached(0, "rev2")["checked"].toBool());
        QVERIFY(!cached(6, "rev1")["checked"].toBool());
        cards.start(results, {}, true, [&] { ++updates; });
        QVERIFY(cards.busy());
        cards.stop();
        QVERIFY(!cards.busy());
    }
    void restartDownloads() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LLM_STUDIO_HOME",dir.path().toUtf8());
        for (auto sub : {"cache/downloads","config/profiles","models","run/studio-windows"})
            QVERIFY(QDir().mkpath(path(sub)));
        const QString rev(40,'b');
        const QString repo = "example/Model";
        const QString name = "Example-Q4.gguf";
        const QString url = Registry::modelEndpoint + repo + "/resolve/" + rev + "/" + name;
        Map file{{"rfilename",name},{"size",7},{"lfs",Map{{"sha256",digest("ABCDEFG")}}}};
        const auto options = parse({{"id",repo},{"sha",rev},{"siblings",List{file}}});
        QCOMPARE(options.size(),1);
        const auto tmp = path("cache/downloads/"+digest(url)+".part");
        {
            Library lib;
            const auto model = options.first().toMap();
            auto part = model.value("files").toList().first().toMap();
            part["url"] = url;
            lib.transfer.begin(model,{part},true);
            QFile f(tmp);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write("ABC"),3);
            lib.transfer.interruptAll();
        }
        Library restored;
        QCOMPARE(restored.transfer.tasks().size(),1);
        QCOMPARE(restored.transfer.status()["phase"].toString(),"已暂停");
        QCOMPARE(restored.transfer.status()["done"].toLongLong(),3);
        QCOMPARE(restored.transfer.status()["total"].toLongLong(),7);
        restored.transfer.cancel();
        QVERIFY(!QFileInfo::exists(tmp));
        Library afterCancel;
        QVERIFY(!afterCancel.transfer.busy());
    }
    void modelDownloadRoute() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LLM_STUDIO_HOME", dir.path().toUtf8());
        QVERIFY(QDir().mkpath(path("cache/downloads")));
        QVERIFY(QDir().mkpath(QFileInfo(path("config/settings.json")).absolutePath()));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const auto url = QString("http://127.0.0.1:%1/").arg(server.serverPort());
        Transfer model, tool;
        QVERIFY(write("config/settings.json", {{"modelDownloadProxy",true}}));
        model.begin({{"id","image"},{"picture",true}}, {Map{{"url",url+"image"},{"size",4}}});
        QCOMPARE(model.net.proxy().type(), QNetworkProxy::DefaultProxy);
        QTRY_VERIFY(server.hasPendingConnections());
        auto *first = server.nextPendingConnection();
        QTRY_VERIFY(first->bytesAvailable());
        first->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nte");
        QTRY_COMPARE(model.out.size(), 2);
        QVERIFY(write("config/settings.json", {{"modelDownloadProxy",false}}));
        model.reconnectModel();
        QCOMPARE(model.net.proxy().type(), QNetworkProxy::NoProxy);
        QTRY_VERIFY(server.hasPendingConnections());
        auto *next = server.nextPendingConnection();
        QTRY_VERIFY(next->peek(2048).toLower().contains("range: bytes=2-"));
        model.pause();
        tool.setProperty("tool", true);
        tool.begin({{"id","tool"},{"picture",true}}, {Map{{"url",url+"tool"},{"size",4}}});
        QCOMPARE(tool.net.proxy().type(), QNetworkProxy::DefaultProxy);
#ifdef Q_OS_WIN
        QVERIFY(tool.net.proxyFactory());
        QVERIFY(!tool.reply->request().attribute(QNetworkRequest::Http2AllowedAttribute).toBool());
        QVERIFY(!model.net.proxyFactory());
#endif
        auto *original = tool.reply.data();
        QVERIFY(write("config/settings.json", {{"modelDownloadProxy",true}}));
        tool.reconnectModel();
        QCOMPARE(tool.reply.data(), original);
        model.reconnectModel();
        QCOMPARE(model.status()["phase"], "已暂停");
        model.resume();
        QCOMPARE(model.net.proxy().type(), QNetworkProxy::DefaultProxy);
        tool.cancel();
        model.cancel();
    }
    void parallelDownloads() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LLM_STUDIO_HOME",dir.path().toUtf8());
        for (auto sub : {"cache/downloads","config/profiles","models","run/studio-windows"})
            QVERIFY(QDir().mkpath(path(sub)));
        QVERIFY(write("config/settings.json",{{"models",path("models")}}));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost,0));
        Library lib;
        auto enqueue = [&](const QString &id) {
            Map f{{"url",QString("http://127.0.0.1:%1/").arg(server.serverPort())+id},
                  {"path","demo/"+id+"/file.gguf"},{"role","weight"},{"size",4},{"sha256",digest("test")}};
            lib.enqueue({{"id",id},{"repo","demo/"+id},{"files",List{f}}},{f});
        };
        enqueue("one");
        enqueue("two");
        enqueue("two");
        QCOMPARE(lib.transfer.tasks().size(),2);
        QTRY_VERIFY(server.hasPendingConnections());
        auto *first = server.nextPendingConnection();
        QTRY_VERIFY(server.hasPendingConnections());
        auto *second = server.nextPendingConnection();
        QTRY_VERIFY(first->bytesAvailable() && second->bytesAvailable());
        if (first->peek(64).contains("/two")) std::swap(first,second);
        first->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nte");
        QTRY_VERIFY(lib.transfer.status()["speed"].toDouble() > 0);
        QTRY_COMPARE(lib.transfer.status()["speed"].toDouble(),0.);
        lib.transfer.pause();
        QCOMPARE(lib.transfer.status()["phase"].toString(),"已暂停");
        second->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\ntest");
        second->disconnectFromHost();
        QTRY_VERIFY(!lib.find("two").isEmpty());
        QCOMPARE(lib.transfer.tasks().size(),1);
        enqueue("three");
        lib.transfer.cancel();
        QVERIFY(lib.transfer.busy());
        QCOMPARE(lib.transfer.tasks().size(),1);
        auto *third = lib.transfer.tasks().first().value<Transfer *>();
        QCOMPARE(third->modelId(),"three");
        third->cancel();
        QVERIFY(!lib.transfer.busy());
        QVERIFY(!lib.find("two").isEmpty());
    }
    void draftMatching() {
        const QString repo = "incoai/Example-8B-DFlash2";
        const List files{Map{{"rfilename","config.json"}},Map{{"rfilename","model.safetensors"}}};
        Map card{{"id",repo},{"sha",QString(40,'b')},{"siblings",files},
                 {"cardData",Map{{"base_model",List{"vendor/Example-8B"}}}}};
        Map model{{"repo","custom/Model-GGUF"},{"baseModels",List{"vendor/Example-8B"}}};
        QCOMPARE(Library::matchDraft(model,{card}).value("repo").toString(),repo);
        QVERIFY(Library::matchDraft(model,{card,card}).isEmpty());
        model["baseModels"] = List{"another/Example-8B"};
        QVERIFY(Library::matchDraft(model,{card}).isEmpty());
        model.remove("baseModels");
        model["repo"] = "unsloth/Example-8B-Next-GGUF";
        QVERIFY(Library::matchDraft(model,{card}).isEmpty());
        model["repo"] = "unsloth/Example-8B-GGUF";
        QVERIFY(!Library::matchDraft(model,{card}).isEmpty());
        card["id"] = "other/Example-8B-DFlash2";
        QVERIFY(Library::matchDraft(model,{card}).isEmpty());
        card["id"] = repo;
        card["siblings"] = List{Map{{"rfilename","model.gguf"}}};
        QVERIFY(Library::matchDraft(model,{card}).isEmpty());
    }
    void draftBindingByEngine() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LLM_STUDIO_HOME",dir.path().toUtf8());
        for (QString d:{"config/profiles","run/studio-windows","models","cache/downloads"})
            QVERIFY(QDir().mkpath(path(d)));
        const QString legacy="_shared/DFlash2/old";
        const Map one{{"id","one"},{"repo","org/Base-8B"},{"draft",legacy}};
        const Map two{{"id","two"},{"repo","org/Base-8B"},{"draft",legacy}};
        QVERIFY(write("config/settings.json",{{"models",path("models")}}));
        QVERIFY(write("config/models.json",{{"models",List{one,two}}}));
        Library lib;
        const QString file="draft-Q8_0.gguf";
        const Map meta{{"id","vendor/Base-8B-DFlash2"},{"sha",QString(40,'a')},
                       {"siblings",List{Map{{"rfilename",file},{"size",4},{"lfs",Map{{"sha256",digest("stub")}}}}}}};
        const Map choice{{"engine","llama"},{"file",file}};
        const auto plan=DraftFiles::updatePlan(one,meta,choice);
        const auto pkg=plan["target"].toMap();
        const auto folder=pkg["folder"].toString();
        QVERIFY(!folder.isEmpty());
        const auto url=pkg.value("files").toList().first().toMap()["url"].toString();
        QFile part(path("cache/downloads/"+digest(url)+".part"));
        QVERIFY(part.open(QIODevice::WriteOnly));
        QCOMPARE(part.write("stub"),4);
        part.close();
        QVERIFY(!lib.enqueueDraftUpdate("two",meta,plan["base"].toString(),"direct",choice));
        QVERIFY(lib.enqueueDraftUpdate("one",meta,plan["base"].toString(),"direct",choice));
        QTRY_VERIFY(!lib.transfer.busy());
        QCOMPARE(lib.find("one")["draft"],legacy);
        QCOMPARE(DraftFiles::binding(lib.find("one"),"llama"),folder);
        QCOMPARE(lib.find("two"),two);
        QVERIFY(!DraftFiles::ggufPath(lib.find("one")).isEmpty());
        const auto reuse=DraftFiles::updatePlan(two,meta,choice);
        QVERIFY(reuse["reuse"].toBool());
        QVERIFY(lib.enqueueDraftUpdate("two",meta,reuse["base"].toString(),"direct",choice));
        QTRY_VERIFY(!lib.transfer.busy());
        QCOMPARE(DraftFiles::binding(lib.find("two"),"llama"),folder);
        lib.unlinkDraft("one","llama");
        QCOMPARE(lib.find("one")["draft"],legacy);
        QVERIFY(DraftFiles::binding(lib.find("one"),"llama").isEmpty());
        QVERIFY(!DraftFiles::ggufPath(lib.find("two")).isEmpty());
    }
    void draftComponents() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LLM_STUDIO_HOME", dir.path().toUtf8());
        for (QString d : {"run", "config/profiles", "models", "cache/downloads"})
            QVERIFY(QDir().mkpath(path(d)));
        const auto record = Registry::defaultTool().record();
        QVERIFY(QDir().mkpath(QFileInfo(path(record)).absolutePath()));
        QVERIFY(write("config/settings.json", {{"models",path("models")},{"active","first"}}));
        List models{Map{{"repo","demo/model"},{"id","first"},{"quant","Q4"}},
                    Map{{"repo","demo/model"},{"id","second"},{"quant","Q8"}}};
        QVERIFY(write("config/models.json",{{"models",models}}));
        Library lib;
        const QString repo = "example/test-DFlash2";
        Map metadata{{"id",repo},{"sha",QString(40,'c')}};
        QVERIFY(Library::draftPackage(metadata,repo).isEmpty());
        const QByteArray config = "{}";
        const auto blob = QCryptographicHash::hash(QByteArray("blob 2") + '\0' + config,QCryptographicHash::Sha1).toHex();
        metadata["siblings"] = List{Map{{"rfilename","config.json"},{"size",2},{"blobId",QString::fromLatin1(blob)}},
                                    Map{{"rfilename","model.safetensors"},{"size",4},{"lfs",Map{{"sha256",digest("demo")}}}}};
        const auto pkg = Library::draftPackage(metadata,repo);
        QVERIFY(!pkg.isEmpty());
        const auto folder = pkg.value("folder").toString();
        metadata["sha"] = QString(40,'d');
        QVERIFY(Library::draftPackage(metadata,repo).value("folder") != folder);
        QVERIFY(Library::draftPackage(metadata,repo,"_shared/DFlash2/../test").isEmpty());
        for (const auto &v : pkg.value("files").toList()) {
            const auto url = v.toMap().value("url").toString();
            QFile f(path("cache/downloads/" + digest(url) + ".part"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(url.endsWith("json") ? config : QByteArray("demo"));
        }
        lib.transfer.begin({{"id","draft-demo"},{"componentOnly",true},{"draftPackage",pkg}},pkg.value("files").toList());
        QTRY_VERIFY_WITH_TIMEOUT(!lib.transfer.busy(),5000);
        QCOMPARE(lib.models(),models);
        QCOMPARE(settings()["active"].toString(),"first");
        QVERIFY(Library::draftReady(folder));
        QVERIFY(!Library::draftReady("../models/" + folder));
        QCOMPARE(lib.drafts().size(),1);
        // Installed package is reused only after hash verification.
        lib.resolveDraft(lib.find("first"),pkg);
        QTRY_COMPARE(lib.find("first").value("draft").toString(),folder);
        lib.bindDraft("first",{});
        QVERIFY(write(record,{{"key","first"}}));
        lib.bindDraft("first",folder);
        QVERIFY(!lib.find("first").contains("draft"));
        QVERIFY(QFile::remove(path(record)));
        lib.bindDraft("first",folder);
        lib.bindDraft("second",folder);
        QCOMPARE(lib.drafts().first().toMap()["references"].toStringList().size(),2);
        lib.bindDraft("first",{});
        lib.removeDraft(folder);
        QVERIFY(Library::draftReady(folder));
        QCOMPARE(lib.find("second")["draft"].toString(),folder);
        QSignalSpy messages(&lib,&Library::message);
        lib.verifyDraft(folder);
        QTRY_VERIFY(!messages.isEmpty());
        QVERIFY(messages.last().first().toString().contains("通过"));
        QFile f(path("models/" + folder + "/model.safetensors"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("oops");
        f.close();
        messages.clear();
        lib.verifyDraft(folder);
        QTRY_VERIFY(!messages.isEmpty());
        QVERIFY(messages.last().first().toString().contains("不一致"));
        const auto update = Library::draftPackage(metadata,repo);
        lib.bindDraft("first",folder);
        for (const auto &v : update.value("files").toList()) {
            const auto url = v.toMap().value("url").toString();
            QFile part(path("cache/downloads/" + digest(url) + ".part"));
            QVERIFY(part.open(QIODevice::WriteOnly));
            part.write(url.endsWith("json") ? config : QByteArray("demo"));
        }
        lib.resolveDraft(lib.find("first"),update);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.transfer.busy() || lib.transfer.status()["phase"] == "失败",5000);
        QVERIFY2(!lib.transfer.busy(), qPrintable(lib.transfer.status()["error"].toString()));
        QVERIFY(!QFileInfo::exists(path("run/backups/models/first")));
        QCOMPARE(lib.find("first").value("draft"),update.value("folder"));
        QCOMPARE(lib.find("second").value("draft").toString(),folder);
        QCOMPARE(lib.drafts().size(),2);

        // A CLI update must keep the other model on its previous package.
        metadata["sha"] = QString(40,'e');
        const QByteArray newConfig = "[]";
        const auto configHash = QCryptographicHash::hash(QByteArray("blob 2") + '\0' + newConfig,QCryptographicHash::Sha1).toHex();
        metadata["siblings"] = List{Map{{"rfilename","config.json"},{"size",2},{"blobId",QString::fromLatin1(configHash)}},
                                    Map{{"rfilename","model.safetensors"},{"size",4},{"lfs",Map{{"sha256",digest("demo")}}}}};
        const auto plan = DraftFiles::updatePlan(lib.find("first"),metadata);
        const auto base = plan.value("base").toString();
        const auto target = plan.value("target").toMap();
        QCOMPARE(plan.value("bytes").toLongLong(),2);
        QVERIFY(!lib.enqueueDraftUpdate("first",metadata,"stale","direct"));
        const auto url = target["files"].toList().first().toMap()["url"].toString();
        QFile part(path("cache/downloads/" + digest(url) + ".part"));
        QVERIFY(part.open(QIODevice::WriteOnly));
        part.write("xx");
        part.close();
        QVERIFY(lib.enqueueDraftUpdate("first",metadata,base,"direct"));
        QTRY_COMPARE(lib.transfer.status()["phase"].toString(),QString("失败"));
        QCOMPARE(lib.find("first")["draft"],update.value("folder"));
        lib.transfer.cancel();
        QVERIFY(part.open(QIODevice::WriteOnly));
        part.write(newConfig);
        part.close();
        QVERIFY(lib.enqueueDraftUpdate("first",metadata,base,"direct"));
        QTRY_VERIFY_WITH_TIMEOUT(!lib.transfer.busy(),5000);
        QCOMPARE(lib.find("first")["draft"],target.value("folder"));
        QCOMPARE(lib.find("second")["draft"],folder);
        QVERIFY(Library::draftReady(update.value("folder").toString()));
        QVERIFY(Library::draftReady(folder));
        auto reuse = DraftFiles::updatePlan(lib.find("second"),metadata);
        QVERIFY(reuse.value("reuse").toBool());
        QCOMPARE(reuse.value("bytes").toLongLong(),0);
        QVERIFY(lib.enqueueDraftUpdate("second",metadata,reuse.value("base").toString(),"direct"));
        QTRY_VERIFY_WITH_TIMEOUT(!lib.transfer.busy(),5000);
        QCOMPARE(lib.find("second")["draft"],target.value("folder"));
        QCOMPARE(lib.drafts().size(),3);
        QCOMPARE(settings()["active"].toString(),"first");
        QCOMPARE(lib.models().size(),2);
    }

    void downloadedEditions() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LLM_STUDIO_HOME",dir.path().toUtf8());
        const QString repo="sample/Model-8B-GGUF";
        QVERIFY(QDir().mkpath(path("config")));
        QVERIFY(QDir().mkpath(path("models/"+repo)));
        QVERIFY(write("config/settings.json",{{"models",path("models")}}));
        List siblings;
        for (const QString name : {"Model-Q8_0-00001-of-00002.gguf","Model-Q8_0-00002-of-00002.gguf",
                                   "Model-MTP-Q8_0.gguf","Model-no-MTP-Q8_0.gguf"}) {
            siblings << Map{{"rfilename",name},{"size",4},{"lfs",Map{{"sha256",digest("test")}}}};
        }
        Library lib;
        lib.options=parse({{"id",repo},{"sha",QString(40,'a')},{"siblings",siblings}});
        QCOMPARE(lib.options.size(),3);
        const auto local=lib.options.last().toMap();
        lib.items={local};
        const auto parts=local.value("files").toList();
        auto save=[](const QVariant &v) {
            QFile f(path("models/"+v.toMap().value("path").toString()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write("test"),4);
        };
        save(parts.first());
        lib.refreshVariants();
        QCOMPARE(lib.options.last().toMap().value("localStatus").toString(),QString("分片不完整"));
        save(parts.last());
        lib.refreshVariants();
        QVERIFY(lib.options.last().toMap().value("installed").toBool());
        for (int i=0; i<2; ++i) {
            const auto row=lib.options[i].toMap();
            QVERIFY(!row.contains("installed"));
            QCOMPARE(row.value("editionFlags").toStringList().contains("mtp"),i==0);
        }
        auto replaced=local;
        auto changed=parts.last().toMap();
        changed["sha256"]=digest("diff");
        replaced["files"]=List{parts.first(),changed};
        lib.options.last()=replaced;
        lib.refreshVariants();
        QVERIFY(!lib.options.last().toMap().contains("installed"));
        QCOMPARE(lib.options.last().toMap().value("localStatus").toString(),QString("本地版本不同"));
    }
    void downloadWhileRunning_data() {
        QTest::addColumn<QString>("repo");
        QTest::addColumn<int>("projection");
        QTest::newRow("unknown") << QString("example/Document-Vision-GGUF") << 1;
        QTest::newRow("ocr") << QString("prithivMLmods/Xiaomi-OCR-0-GGUF") << 0;
        QTest::newRow("optional-draft") << QString("example/Qwen4-35B-A3B-GGUF") << -1;
    }
    void downloadWhileRunning() {
        QFETCH(QString, repo);
        QFETCH(int, projection);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LLM_STUDIO_HOME", dir.path().toUtf8());
        for (QString s : {"config/profiles", "run", "models", "cache/downloads"})
            QVERIFY(QDir().mkpath(path(s)));
        const auto record = Registry::defaultTool().record();
        QVERIFY(QDir().mkpath(QFileInfo(path(record)).absolutePath()));
        QVERIFY(write(record, {{"key", "qwen4"}}));
        QVERIFY(write("config/settings.json", {{"models", path("models")}, {"active", "qwen4"}}));
        QVERIFY(write("config/models.json", {{"models", List{Map{{"id", "qwen4"}}}}}));
        const QString rev(40, 'a');
        List siblings;
        for (QString name : {"Xiaomi-OCR-0.Q4_K_M.gguf", "Xiaomi-OCR-0.mmproj-f16.gguf",
                             "Xiaomi-OCR-0.mmproj-bf16.gguf", "Xiaomi-OCR-0.imatrix.gguf",
                             "Xiaomi-OCR-0.BF16.gguf"}) {
            if (projection != 0)
                name.replace("Xiaomi-OCR-0", "Document");
            const auto payload = name.contains("Q4") ? QString("q") : name;
            siblings << Map{{"rfilename", name}, {"size", payload.size()}, {"lfs", Map{{"sha256", digest(payload)}}}};
            if (!name.contains("Q4")) {
                const auto url = Registry::modelEndpoint + repo + "/resolve/" + rev + "/" + name;
                QFile f(path("cache/downloads/" + digest(url) + ".part"));
                QVERIFY(f.open(QIODevice::WriteOnly));
                QCOMPARE(f.write(payload.toUtf8()), payload.size());
            }
        }
        const auto variants = parse({{"id", repo}, {"sha", rev}, {"siblings", siblings}});
        QCOMPARE(variants.size(), 2);
        auto m = variants.last().toMap();
        QCOMPARE(m["quant"].toString(), "BF16");
        QCOMPARE(isXiaomiOcr(m), projection == 0);
        QCOMPARE(m.contains("draft"), projection == -1);
        QCOMPARE(m.value("projectors").toList().size(), 2);
        Library lib;
        QVERIFY(lib.setProperty("variants", variants));
        QSignalSpy installed(&lib, &Library::changed);
        lib.install(1, true, 99);
        QVERIFY(!lib.transfer.busy());
        lib.install(1, projection >= 0, projection);
        QTRY_COMPARE_WITH_TIMEOUT(installed.count(), 1, 5000);
        const auto files = lib.find(idOf(m)).value("files").toList();
        QCOMPARE(files.size(), projection >= 0 ? 2 : 1);
        const auto saved = lib.find(idOf(m));
        QVERIFY(!saved.contains("draft") && !saved.contains("projectors"));
        QVERIFY(!saved.value("family").toString().isEmpty());
        if (projection >= 0)
            QCOMPARE(files.last(), m.value("projectors").toList().at(projection));
        for (const auto &file : files) {
            const auto rel = file.toMap().value("path").toString();
            QCOMPARE(sha(path("models/" + rel)), digest(rel.section('/', -1)));
        }
        QVERIFY(!lib.options.first().toMap().value("installed").toBool());
        QVERIFY(lib.options.last().toMap().value("installed").toBool());
        lib.install(1, false);
        QVERIFY(!lib.transfer.busy());
        if (projection < 0) {
            QVERIFY(lib.options.last().toMap().value("canAddVision").toBool());
            lib.install(1, true, 0);
            QTRY_COMPARE_WITH_TIMEOUT(installed.count(), 2, 5000);
            QCOMPARE(lib.find(idOf(m)).value("files").toList().size(), 2);
            QVERIFY(!lib.options.last().toMap().value("canAddVision").toBool());
        }
        QCOMPARE(settings()["active"].toString(), "qwen4");
        QCOMPARE(read(record)["key"].toString(), "qwen4");
        QVERIFY(!lib.find("qwen4").isEmpty());
    }
    void resumeAndInstall() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LLM_STUDIO_HOME", dir.path().toUtf8());
        for (QString s : {"config/profiles", "run", "models", "cache/downloads"})
            QVERIFY(QDir().mkpath(path(s)));
        const auto record = Registry::defaultTool().record();
        QVERIFY(QDir().mkpath(QFileInfo(path(record)).absolutePath()));
        QVERIFY(write("config/settings.json", {{"models", path("models")}}));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        bool range = false;
        connect(&server, &QTcpServer::newConnection, this, [&] {
            auto *s = server.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, this, [s, &range] {
                auto req = s->readAll();
                range = req.contains("Range: bytes=3-") || req.toLower().contains("range: bytes=3-");
                s->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 4\r\nContent-Range: bytes "
                         "3-6/7\r\nConnection: close\r\n\r\nDEFG");
                s->disconnectFromHost();
            });
        });
        Library lib;
        auto url = QString("http://127.0.0.1:%1/demo").arg(server.serverPort());
        auto rel = "demo/Qwen4-35B-A3B/demo.gguf";
        QFile f(path("cache/downloads/" + digest(url) + ".part"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("ABC");
        f.close();
        Map file{{"url", url}, {"role", "weight"}, {"size", 7}, {"path", rel}, {"sha256", digest("ABCDEFG")}};
        Map m{{"id", "test"},
              {"repo", "demo/Qwen4-35B-A3B"},
              {"family", "Qwen4-35B-A3B"},
              {"files", List{file}}};
        QSignalSpy installed(&lib, &Library::changed);
        lib.transfer.begin(m, {file});
        QTRY_COMPARE_WITH_TIMEOUT(installed.count(), 1, 6000);
        QVERIFY(range);
        QCOMPARE(sha(path("models/" + QString(rel))), digest("ABCDEFG"));
        QCOMPARE(settings()["active"].toString(), "test");
        QVERIFY(!lib.transfer.busy());
        QVERIFY(write(record, {{"key", "test"}}));
        lib.remove("test");
        QVERIFY(!lib.find("test").isEmpty());
        QVERIFY(QFile::remove(path(record)));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("BADHASH");
        f.close();
        lib.transfer.begin(m, {file});
        QTRY_COMPARE_WITH_TIMEOUT(lib.transfer.status()["phase"].toString(), QString("失败"), 3000);
        QCOMPARE(sha(path("models/" + QString(rel))), digest("ABCDEFG"));
        lib.transfer.cancel();
        const auto backup = path("run/backups/models/test/" + QString(rel));
        QVERIFY(!QFileInfo::exists(backup));
        for (const QString version : {"1234567", "7654321"}) {
            const auto old = sha(path("models/" + QString(rel)));
            file["sha256"] = digest(version);
            m["files"] = List{file};
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(version.toUtf8());
            f.close();
            installed.clear();
            lib.transfer.begin(m, {file});
            QTRY_COMPARE_WITH_TIMEOUT(installed.count(), 1, 5000);
            QCOMPARE(sha(backup), old);
            QCOMPARE(sha(path("models/" + QString(rel))), digest(version));
            QCOMPARE(QDir(path("run/backups/models")).entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot),
                     QStringList{"test"});
        }
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("abcdefg");
        f.close();
        file["sha256"] = digest("abcdefg");
        m["files"] = List{file};
        QVERIFY(QFile::rename(path("config/models.json"), path("config/hold.json")));
        QVERIFY(QDir().mkdir(path("config/models.json")));
        lib.transfer.begin(m, {file});
        QTRY_COMPARE_WITH_TIMEOUT(lib.transfer.status()["phase"].toString(), QString("失败"), 3000);
        QCOMPARE(sha(backup), digest("1234567"));
        QCOMPARE(sha(path("models/" + QString(rel))), digest("7654321"));
    }
};
QTEST_GUILESS_MAIN(DownloadTest)
#include "transfer_test.moc"

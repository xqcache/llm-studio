#include "ocr/Documents.h"
#include <QPdfDocument>
#include <QPdfSelection>
#include <QPdfWriter>
#include <QPainter>
#include "engine/Studio.h"
#include "engine/UiLanguage.h"
#include "engine/Tools.h"
#include "models/Match.h"
#include "images/ImageRelease.h"
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QPalette>
#include <QStyleHints>
#include <QClipboard>
#include <QQuickWindow>
#include <QQuickItem>
#include <QQuickTextDocument>
#include <QTextDocument>
#include <QQuickStyle>
#include <QtTest>

using namespace Data;
// Repeater delegates belong to the visual tree, not the QObject parent chain.
static QQuickItem *findVisual(QQuickItem *root, const QString &name) {
    if (root->objectName() == name)
        return root;
    for (auto *item : root->childItems()) {
        if (auto *match = findVisual(item, name))
            return match;
    }
    return nullptr;
}

struct TestWindow {
    Tools tools;
    Library library;
    Studio studio{&library};
    QQmlApplicationEngine engine;
    TestWindow() {
        // Never start a remote feed during an unrelated offscreen UI test.
        static_cast<Discovery *>(library.feed())->endpoint = "qrc:/offline-feed";
        static_cast<Discovery *>(studio.images.feed())->endpoint = "qrc:/offline-feed";
        static_cast<Discovery *>(library.feed())->versions.endpoint = "qrc:/offline-feed/";
        static_cast<Discovery *>(studio.images.feed())->versions.endpoint = "qrc:/offline-feed/";
        engine.rootContext()->setContextProperty("toolsManager", &tools);
        engine.rootContext()->setContextProperty("studio", &studio);
        engine.rootContext()->setContextProperty("library", &library);
        engine.rootContext()->setContextProperty("transfer", &library.transfer);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        // Keep the host device out of documentation screenshots.
        if (window() && qEnvironmentVariableIsSet("LLM_STUDIO_TEST_SHOTS")) {
            for (auto *item : window()->findChildren<QQuickItem *>()) {
                const auto label = item->property("text").toString();
                if (!label.isEmpty() && label == studio.property("chip").toString())
                    item->setProperty("text", "Apple Silicon");
                if (label.endsWith(" 统一内存"))
                    item->setProperty("text", "32 GiB 统一内存");
            }
        }
    }
    QQuickWindow *window() const { return qobject_cast<QQuickWindow *>(engine.rootObjects().value(0)); }
};

class StudioUi : public QObject {
    Q_OBJECT
    QTemporaryDir fixture;
  private slots:
    void initTestCase() {
        QVERIFY(fixture.isValid());
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,fixture.path()+"/test-prefs");
        qputenv("LLM_STUDIO_HOME", fixture.path().toUtf8());
        for (QString d : {"config", "run", "models"})
            QVERIFY(QDir().mkpath(path(d)));
        QQuickStyle::setStyle("Basic");
        QVERIFY(write("config/settings.json", {{"models", path("models")}, {"reduceMotion", true}}));
    }

    void stoppedOcrToolMismatch() {
        const auto original = settings();
        auto restore = qScopeGuard([&] { write("config/settings.json", original); });
        auto demo = original;
        demo["defaultEngine"] = "splash";
        QVERIFY(write("config/settings.json", demo));
        TestWindow view;
        auto *w = view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        QTRY_VERIFY(w->property("off").toBool());
        QCOMPARE(w->property("engineId").toString(), QString("splash"));
        w->setProperty("page", 3);
        const Map target{{"id", "ocr"}, {"family", "Xiaomi-OCR-0"}};
        QVERIFY(QMetaObject::invokeMethod(w, "switchTo", Q_ARG(QVariant, QVariant(target))));
        QTRY_VERIFY(findVisual(w->contentItem(), "confirmAccept"));
        auto *go = findVisual(w->contentItem(), "confirmAccept");
        QCOMPARE(go->property("text").toString(), QString("前往推理工具"));
        QVERIFY(QMetaObject::invokeMethod(go, "clicked"));
        QTRY_COMPARE(w->property("page").toInt(), 7);
        QCOMPARE(settings().value("defaultEngine").toString(), QString("splash"));
        QCOMPARE(settings().value("active"), original.value("active"));
    }

    void switchModelAndTool() {
        const auto original = settings();
        const auto server = path("engines/llama.cpp/llama-server");
        auto restore = qScopeGuard([&] {
            write("config/settings.json", original);
            QFile::remove(path("config/models.json"));
            QFile::remove(server);
        });
        QVERIFY(QDir().mkpath(QFileInfo(server).absolutePath()));
        QFile stub(server);
        QVERIFY(stub.open(QIODevice::WriteOnly));
        stub.close();
        QVERIFY(stub.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
        const Map previous{{"id","old"}, {"family","Example"}, {"repo","example/old"}, {"quant","Q4"}, {"files",List{}}};
        const Map target{{"id","ocr"}, {"family","Xiaomi-OCR-0"}, {"repo","example/ocr"}, {"quant","BF16"}, {"files",List{}}};
        QVERIFY(write("config/models.json", {{"models", List{previous, target}}}));
        auto demo = original;
        demo["active"] = "old";
        demo["defaultEngine"] = "splash";
        QVERIFY(write("config/settings.json", demo));
        TestWindow view;
        auto *w = view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        w->setProperty("page", 3);
        auto choose = [&](const QString &button) {
            QVERIFY(QMetaObject::invokeMethod(w, "switchTo", Q_ARG(QVariant, QVariant(target))));
            QTRY_VERIFY(findVisual(w->contentItem(), "confirmAccept"));
            QCOMPARE(findVisual(w->contentItem(), "confirmAccept")->property("text").toString(), QString("同时切换"));
            auto *item = findVisual(w->contentItem(), button);
            QVERIFY(item && QMetaObject::invokeMethod(item, "clicked"));
        };
        choose("confirmCancel");
        QCOMPARE(settings().value("active").toString(), QString("old"));
        QCOMPARE(settings().value("defaultEngine").toString(), QString("splash"));
        QCOMPARE(w->property("page").toInt(), 3);
        QVERIFY(!view.studio.chooseWithTool("ocr", "splash"));
        QVERIFY(write("run/llama.pid", {{"pid", 0}}));
        QVERIFY(!view.studio.chooseWithTool("ocr", "llama"));
        QVERIFY(QFile::remove(path("run/llama.pid")));
        QCOMPARE(settings().value("active").toString(), QString("old"));
        QCOMPARE(settings().value("defaultEngine").toString(), QString("splash"));
        choose("confirmAccept");
        QTRY_COMPARE(w->property("page").toInt(), 0);
        QCOMPARE(w->property("engineId").toString(), QString("llama"));
        QCOMPARE(settings().value("defaultEngine").toString(), QString("llama"));
        QCOMPARE(settings().value("active").toString(), QString("ocr"));
        QCOMPARE(view.studio.property("profile").toMap().value("maxContext").toString(), QString("8K"));
        QVERIFY(w->property("off").toBool());
    }

#ifdef STUDIO_TEST_WORKER
    void desktopLaunchAndReconnect() {
        const auto original = settings();
        const auto server = path("engines/llama.cpp/llama-server");
        const auto weight = path("models/fixture.gguf");
        const auto oldPictures = read("config/pictures.json");
        auto restore = qScopeGuard([&] {
            Ipc::call({{"op","image"},{"action","stop"}});
            Ipc::call({{"op","shutdown"}});
            if (oldPictures.isEmpty()) QFile::remove(path("config/pictures.json"));
            else write("config/pictures.json",oldPictures);
            write("config/settings.json",original);
            QFile::remove(path("config/models.json"));
            QFile::remove(path("config/profiles/llama/example.json"));
            QFile::remove(server);
            QFile::remove(weight);
        });
        QVERIFY(QDir().mkpath(QFileInfo(server).absolutePath()));
        QVERIFY(QFile::copy(QString::fromUtf8(STUDIO_TEST_WORKER),server));
        QFile file(weight);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write("test")==4);
        file.close();
        const Map part{{"role","weight"},{"path","fixture.gguf"},{"size",4}};
        const Map item{{"id","example"},{"alias","demo"},{"repo","example/demo"},{"family","Example"},{"files",List{part}}};
        QVERIFY(write("config/models.json",{{"models",List{item}}}));
        auto demo=original;
        demo["active"]="example";
        demo["defaultEngine"]="llama";
        QVERIFY(write("config/settings.json",demo));
        QTcpServer port;
        port.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(port.listen(QHostAddress::LocalHost,0));
        const auto endpoint=port.serverPort();
        port.close();
        QVERIFY(QDir().mkpath(path("config/profiles/llama")));
        QVERIFY(write("config/profiles/llama/example.json",{{"port",endpoint},{"maxContext","8K"}}));
        QString generation;
        {
            TestWindow view;
            auto *w=view.window();
            QVERIFY(w && QTest::qWaitForWindowExposed(w));
            auto *start=findVisual(w->contentItem(),"power");
            QTRY_VERIFY(start && start->isEnabled() && start->isVisible());
            QVERIFY(QMetaObject::invokeMethod(start,"clicked"));
            auto *service=qobject_cast<DaemonSession *>(view.studio.services());
            QTRY_VERIFY_WITH_TIMEOUT(!service->selection().isEmpty(),12000);
            generation=service->selection();
            const auto row=service->instances().first().toMap();
            QCOMPARE(row["port"].toInt(),int(endpoint));
            QCOMPARE(row["context"].toInt(),8192);
            QVERIFY(!start->isVisible());
            QTRY_COMPARE(view.studio.property("metrics").toMap().value("outputTokens").toInt(),24);
            QTRY_VERIFY(view.studio.property("log").toString().contains("Health probe"));
            QVERIFY(service->send("hello",QUrl()));
            QTRY_COMPARE(service->property("answer").toString(),QStringLiteral("hello"));
            auto &images=view.studio.images;
            images.share();
            QSignalSpy polished(&images,&Pictures::optimized);
            images.optimizeManaged("scene",generation);
            QTRY_COMPARE(polished.size(),1);
            QCOMPARE(polished.first().first().toString(),QStringLiteral("polished"));
            QVERIFY(port.listen(QHostAddress::LocalHost,0));
            const int imagePort=port.serverPort();
            port.close();
            images.listen(true,imagePort,false,{});
            QTRY_VERIFY(images.listening());
        }
        // A new window must reconnect without starting a second process.
        TestWindow again;
        auto *w=again.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        auto *service=qobject_cast<DaemonSession *>(again.studio.services());
        again.studio.images.share();
        QTRY_VERIFY(again.studio.images.listening());
        again.studio.images.listen(false,0,false,{});
        QTRY_VERIFY(!again.studio.images.listening());
        QTRY_COMPARE(service->selection(),generation);
        QCOMPARE(service->instances().size(),1);
        auto *stop=findVisual(w->contentItem(),"stopInstance");
        QVERIFY(stop && stop->isVisible());
        QVERIFY(QMetaObject::invokeMethod(stop,"clicked"));
        QTRY_VERIFY(findVisual(w->contentItem(),"confirmAccept"));
        QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(),"confirmAccept"),"clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(service->instances().isEmpty() && service->selection().isEmpty(),10000);
    }
#endif
    void concurrentToolDownloads() {
        QVERIFY(QDir().mkpath(path("cache/downloads")));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost,0));
        QHash<QString, QByteArray> requests;
        connect(&server,&QTcpServer::newConnection,this,[&] {
            auto *client = server.nextPendingConnection();
            connect(client,&QTcpSocket::readyRead,client,[&,client] {
                const auto req = client->readAll();
                requests[QString::fromLatin1(req.split(' ').value(1))] = req;
                client->write("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\npart");
            });
        });
        TestWindow view;
        QVERIFY(view.window());
        auto &manager = view.tools;
        const QString base = QString("http://127.0.0.1:%1/").arg(server.serverPort());
        for (int i = 0; i < 2; ++i) {
            auto *t = manager.workers.at(i);
            t->activeRow = i;
            t->busy = true;
            t->download(QUrl(base + QString::number(i)));
        }
        view.library.transfer.begin({{"id","sample"},{"repo","demo/sample"}},
                                    {Map{{"url",base+"model"},{"size",10}}});
        view.window()->setProperty("page",5);
        auto *a = manager.workers.first();
        auto *b = manager.workers.last();
        QTRY_COMPARE(requests.size(),3);
        QTRY_COMPARE(view.window()->property("downloadCount").toInt(),3);
        QTRY_COMPARE(a->archive->size(),4);
        QTRY_COMPARE(b->archive->size(),4);
        a->pause();
        QVERIFY(a->isPaused() && !b->isPaused());
        b->cancel();
        QVERIFY(manager.busy && !b->busy);
        a->resume();
        QTRY_VERIFY(requests["/0"].toLower().contains("range: bytes=4-"));
        a->cancel();
        QVERIFY(!manager.busy);
        QVERIFY(view.library.transfer.busy());
        view.library.transfer.cancel();
        QTRY_COMPARE(view.window()->property("downloadCount").toInt(),0);
    }

    void draftSourceDialog() {
        auto restore=qScopeGuard([] { QFile::remove(path("config/models.json")); });
        Map first{{"id","other"},{"family","Other-3B"},{"repo","org/Other-3B"},{"quant","Q4"},{"files",List{}}};
        Map model{{"id","sample"},{"family","Example-8B"},{"repo","org/Example-8B"},{"quant","Q4_K_M"},{"files",List{}}};
        QVERIFY(write("config/models.json",{{"models",List{first,model}}}));
        TestWindow view;
        auto *w=view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        w->setProperty("page",3);
        QSignalSpy results(&view.library,&Library::sourcesFound);
        QVERIFY(QMetaObject::invokeMethod(w,"showModelFiles",Q_ARG(QVariant,QVariant("sample"))));
        auto *files=w->findChild<QObject *>("modelFiles");
        QVERIFY(files && files->property("fixedModel").toBool());
        QCOMPARE(w->property("page").toInt(),3);
        QTRY_VERIFY(!results.isEmpty());
        QCOMPARE(results.last().first().toString(),QString("sample"));
        QTRY_VERIFY(findVisual(w->contentItem(),"draftEngine"));
        QVERIFY(findVisual(w->contentItem(),"draftRepo"));
        auto *list=findVisual(w->contentItem(),"draftSources");
        QVERIFY(list);
        Map row{{"repo","org/Example-DFlash2"},{"file","one.gguf"},{"quant","Q4_0"},
                {"format","GGUF"},{"revision",QString(40,'a')},{"status","new"},{"bytes",16},{"downloadBytes",16}};
        List rows{row};
        row["file"]="two.gguf";
        row["quant"]="Q8_0";
        rows<<row;
        row["repo"]="other/Example-DFlash2";
        rows<<row;
        const auto tool=results.last().at(1).toString();
        view.library.sourcesFound("other",tool,{{"items",rows}});
        QCOMPARE(list->property("count").toInt(),0);
        view.library.sourcesFound("sample",tool,{{"items",rows}});
        QTRY_COMPARE(list->property("count").toInt(),2);
        QTRY_VERIFY(findVisual(list,"draftVariant"));
        QCOMPARE(findVisual(list,"draftVariant")->property("count").toInt(),2);
        QVERIFY(!view.library.transfer.busy());
    }

    void draftComponents() {
        const auto original = settings();
        auto restore = qScopeGuard([&] {
            write("config/settings.json", original);
            QFile::remove(path("config/models.json"));
        });
        auto demo = original;
        demo["active"] = "sample";
        QVERIFY(write("config/settings.json",demo));
        const QString folder = "_shared/DFlash2/Example-8B";
        const auto base = path("models/" + folder);
        QVERIFY(QDir().mkpath(base));
        for (QString name : {"config.json", "model.safetensors"}) {
            QFile file(base + "/" + name);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("{}");
            if (qEnvironmentVariableIsSet("LLM_STUDIO_TEST_SHOTS") && name == "model.safetensors")
                QVERIFY(file.resize(768LL * 1024 * 1024)); // sparse fixture, no weights
        }
        Map model{{"id","sample"},{"family","Example-8B"},{"repo","example/Example-8B-GGUF"},
                  {"quant","Q4_K_M"},{"files",List{}},{"draft",folder}};
        QVERIFY(write("config/models.json",{{"models",List{model}}}));
        TestWindow view;
        auto *w = view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        w->resize(1060,710);
        w->setProperty("page",3);
        view.library.catalog = List{Map{{"id","incoai/Example-8B-DFlash2"},{"sha",digest("demo release").left(40)},
            {"cardData",Map{{"base_model","example/Example-8B"}}},
            {"siblings",List{Map{{"rfilename","config.json"}},Map{{"rfilename","model.safetensors"}}}}}};
        view.library.catalogStatus = "ready";
        view.library.draftsChanged();
        QVERIFY(!findVisual(w->contentItem(),"autoDraft"));
        QVERIFY(QMetaObject::invokeMethod(w,"showModelFiles",Q_ARG(QVariant,QVariant("sample"))));
        QCOMPARE(w->property("page").toInt(),3);
        auto *files = w->findChild<QObject *>("modelFiles");
        QVERIFY(files);
        QTRY_VERIFY(findVisual(w->contentItem(),"draftEngine"));
        QVERIFY(QMetaObject::invokeMethod(files,"close"));
        w->setProperty("page",3);
        w->setProperty("showDrafts",true);
        QTRY_VERIFY(findVisual(w->contentItem(),"bindDraft"));
        auto *bind = findVisual(w->contentItem(),"bindDraft");
        QCOMPARE(bind->property("text").toString(),QString("解除关联"));
        const auto shots = qEnvironmentVariable("LLM_STUDIO_TEST_SHOTS");
        if (!shots.isEmpty()) {
            QTest::qWait(220);
            QVERIFY(w->grabWindow().save(shots + "/drafts.png"));
        }
        view.library.bindDraft("sample",{});
        QTRY_VERIFY(findVisual(w->contentItem(),"bindDraft") && findVisual(w->contentItem(),"bindDraft")->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(w,"showModelFiles",Q_ARG(QVariant,QVariant("sample"))));
        QTRY_VERIFY(findVisual(w->contentItem(),"draftRepo"));
        QVERIFY(QMetaObject::invokeMethod(files,"close"));
        if (!shots.isEmpty()) {
            QTest::qWait(200);
            QVERIFY(w->grabWindow().save(shots + "/draft-install.png"));
        }
        view.library.bindDraft("sample",folder);
        w->setProperty("page",1);
        QTRY_VERIFY(findVisual(w->contentItem(),"draftEnabledSwitch"));
        QTest::qWait(230);
        auto *toggle = findVisual(w->contentItem(),"draftEnabledSwitch");
        QVERIFY(toggle->isVisible() && toggle->isEnabled());
        if (!shots.isEmpty()) QVERIFY(w->grabWindow().save(shots + "/splashparams.png"));
        QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,toggle->mapToScene(toggle->boundingRect().center()).toPoint());
        QTRY_VERIFY(w->property("dirty").toBool());
        QVERIFY(!w->property("draft").toMap().value("draftEnabled",true).toBool());
        QVERIFY(QDir().mkpath(path("config/profiles")));
        QVERIFY(view.studio.save(w->property("draft").toMap()));
        QVERIFY(!profile(model).value("draftEnabled", true).toBool());
        QVERIFY(QFile::remove(base + "/model.safetensors"));
        QSignalSpy messages(&view.studio,&Studio::message);
        auto incomplete = profile(model);
        incomplete["draftEnabled"] = true;
        incomplete["engine"] = "splash";
        view.studio.launch(incomplete);
        QVERIFY(!messages.isEmpty() && messages.last().first().toString().contains("DFlash2"));
        QVERIFY(!profile(model).value("draftEnabled",true).toBool());
        QVERIFY(QFile::remove(path("config/profiles/sample.json")));
    }

    void discoveryFilters() {
        QVERIFY(ModelCards::marker("Uncensored/demo-GGUF","").isEmpty());
        QVERIFY(ModelCards::marker("demo/Not-Uncensored","not abliterated").isEmpty());
        QVERIFY(ModelCards::marker("demo/Unfiltered-GGUF","").isEmpty());
        QVERIFY(!ModelCards::marker("demo/Model-Ablitereted-GGUF","").isEmpty());
        QVERIFY(!ModelCards::marker("demo/Model-ABLITERATED-GGUF","").isEmpty());
        auto description=ModelCards::marker("demo/Vision-GGUF","An uncensored model.");
        QVERIFY(description.startsWith("模型说明"));
        TestWindow view;
        auto *root=view.window();
        QVERIFY(root);
        QCOMPARE(parameterScale("4B/Model-800M"),QString("0.8B"));
        QCOMPARE(parameterScale("4B/Model-0.8B"),QString("0.8B"));
        QCOMPARE(parameterScale("4B/Model-35B-A3B"),QString("35B"));
        QVERIFY(parameterScale("4B/Model-Q8_0").isEmpty());
        view.library.hits={Map{{"repo","Alice/Text-4B-GGUF"},{"checked",true},{"downloads",123}},
                           Map{{"repo","Alice/Vision-9B-GGUF"},{"marker",description},{"downloads",456}},
                           Map{{"repo","Bob/Model-35B-A3B-uncensored-GGUF"},{"marker","uncensored"},{"downloads",789}},
                           Map{{"repo","Carol/Model-GGUF"},{"failed",true},{"downloads",1}}};
        root->resize(1060,710);
        root->setProperty("page",4);
        QTRY_VERIFY(root->findChild<QObject *>("discoveryResults"));
        auto *grid=root->findChild<QObject *>("discoveryResults");
        auto *filter=root->findChild<QObject *>("uncensoredFilter");
        auto *author=root->findChild<QObject *>("authorFilter");
        auto *choices=root->findChild<QObject *>("authorChoices");
        QVERIFY(filter && author && choices);
        QTRY_COMPARE(choices->property("count").toInt(),4);
        QCOMPARE(grid->property("count").toInt(),4);
        auto *scale=root->findChild<QObject *>("modelScaleFilter");
        QVERIFY(scale);
        QTRY_COMPARE(scale->property("count").toInt(),5);
        QVERIFY(QMetaObject::invokeMethod(scale,"activated",Q_ARG(int,2)));
        QCOMPARE(root->property("languageScale").toString(),QString("9B"));
        QCOMPARE(grid->property("count").toInt(),1);
        filter->setProperty("currentIndex",2);
        QCOMPARE(grid->property("count").toInt(),0);
        filter->setProperty("currentIndex",0);
        QVERIFY(QMetaObject::invokeMethod(scale,"activated",Q_ARG(int,4)));
        QCOMPARE(grid->property("count").toInt(),1);
        QVERIFY(QMetaObject::invokeMethod(root->findChild<QObject *>("resetModelFilters"),"clicked"));
        filter->setProperty("currentIndex",1);
        QCOMPARE(grid->property("count").toInt(),2);
        author->setProperty("text","alice");
        QCOMPARE(grid->property("count").toInt(),1);
        filter->setProperty("currentIndex",2);
        QCOMPARE(grid->property("count").toInt(),1);
        author->setProperty("text","Carol");
        QCOMPARE(grid->property("count").toInt(),0);
        QVERIFY(QMetaObject::invokeMethod(root->findChild<QObject *>("resetModelFilters"),"clicked"));
        QCOMPARE(grid->property("count").toInt(),4);
        QVERIFY(QMetaObject::invokeMethod(choices,"activated",Q_ARG(int,1)));
        QCOMPARE(grid->property("count").toInt(),2);
    }
    void hardwareMatching() {
        const Match::Device unified{36,0,0,true,true}, modest{8,0,0,true,true}, pc{32,12,12040};
        const qint64 gb = 1LL << 30;
        const auto model = [gb](QString q, int size) {
            return Map{{"repo","demo/Generic"},{"quant",q},{"bytes",gb*size},
                       {"files",List{Map{{"role","weight"},{"size",gb*size}}}}};
        };
        auto balanced = model("Q6_K",19);
        balanced["projectors"] = List{Map{{"size",10*gb}},Map{{"size",gb}}};
        balanced["contextLimit"] = 8192;
        const List options{model("LoRA",1), balanced, model("Q8_0",29)};
        const auto match = Match::language(unified,options);
        QCOMPARE(match["index"].toInt(),1);
        QCOMPARE(match["projector"].toInt(),1);
        QCOMPARE(match["context"].toString(),"8K");
        QVERIFY(match["vision"].toBool());
        QVERIFY(!Match::language(modest,options)["ok"].toBool());
        QCOMPARE(Match::language(pc,{model("Q4_K_M",8),model("Q8_0",15)})["index"].toInt(),0);
        auto ocr = model("BF16",1);
        ocr["family"] = "Xiaomi-OCR-0";
        QVERIFY(!Match::language(unified,{ocr})["ok"].toBool());
        const Map gpu{{"id","special"},{"choices",QStringList{"GPU"}},{"minCuda",List{13000}}};
        const Map general{{"id","portable"},{"choices",QStringList{"GPU","CPU"}},{"minCuda",List{12040,0}}};
        const List tools{gpu,general};
        const auto tool = Match::tool(pc,tools,balanced,{}, "special", true);
        QCOMPARE(tool["id"].toString(),"portable");
        QCOMPARE(tool["choice"].toInt(),0);
        QCOMPARE(tool["context"].toString(),"4K");
        const Map current{{"id","active"},{"current","v1"},{"supportsDraft",true},{"choices",QStringList{"ARM"}}};
        QCOMPARE(Match::tool(unified,{current,general},balanced,{},"active",true)["id"].toString(),"active");
        QCOMPARE(Match::tool({16},tools,balanced,{}, {},false)["choice"].toInt(),1);
        QVERIFY(!Match::tool(pc,tools,balanced,"special",{},false)["ok"].toBool());
        const auto image = [gb](QString name) {
            return Map{{"repo","demo/Z-Image-Turbo"},{"file",name},{"size",gb}};
        };
        List parts{image("main.Q4-00001-of-00002.gguf"),image("vae/ae.safetensors"),
                   image("text_encoder/qwen_3_4b.gguf"),image("addon-LoRA.gguf")};
        QVERIFY(!Match::picture(unified,parts)["ok"].toBool());
        parts << image("main.Q4-00002-of-00002.gguf");
        const auto files = Match::picture(unified,parts)["files"].toList();
        QCOMPARE(files.size(),4);
        QVERIFY(!files.contains(parts[3]));
        QVERIFY(!Match::picture(modest,parts)["ok"].toBool());
        List directory{image("transformer/model-00001-of-00002.safetensors"), image("tokenizer/tokenizer.json"),
                       image("text_encoder/model.safetensors"),image("vae/model.safetensors")};
        QVERIFY(!Match::picture(unified,directory)["ok"].toBool());
        directory << image("transformer/model-00002-of-00002.safetensors");
        QVERIFY(Match::picture(unified,directory)["directory"].toBool());
        QVERIFY(!Match::picture(pc,directory)["ok"].toBool());
    }

    void applyRecommendedContext() {
        const auto original = settings();
        auto restore = qScopeGuard([&] {
            write("config/settings.json",original);
            QFile::remove(path("config/models.json"));
            QFile::remove(path("engines/llama.cpp/release.json"));
        });
        QVERIFY(QDir().mkpath(path("engines/llama.cpp")));
        QVERIFY(write("engines/llama.cpp/release.json",{{"tool","llama"},{"version","b9999"}}));
        const Map m{{"id","sample"},{"family","Generic"},{"repo","demo/example"},{"quant","Q4"},{"contextLimit",4096},
                    {"files",List{Map{{"role","weight"},{"path","demo/example/sample.gguf"},{"size",104857600}}}}};
        QVERIFY(write("config/models.json",{{"models",List{m}}}));
        auto demo = original;
        demo["defaultEngine"] = "splash";
        demo["active"] = "sample";
        QVERIFY(write("config/settings.json",demo));
        TestWindow view;
        auto *w = view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        w->setProperty("page",7);
        auto *button = findVisual(w->contentItem(),"aiMatch");
        QTRY_VERIFY(button && button->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(button,"clicked"));
        QTRY_VERIFY(findVisual(w->contentItem(),"confirmAccept"));
        QCOMPARE(w->property("engineId").toString(),"splash");
        QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(),"confirmAccept"),"clicked"));
        QTRY_COMPARE(w->property("page").toInt(),1);
        QCOMPARE(w->property("engineId").toString(),"llama");
        QTRY_VERIFY(findVisual(w->contentItem(),"input_maxContext"));
        QCOMPARE(findVisual(w->contentItem(),"input_maxContext")->property("text").toString(),"4");
        QVERIFY(w->property("anyDirty").toBool());
        QVERIFY(w->property("off").toBool());
        QVERIFY(!QFileInfo::exists(path("config/profiles/llama/sample.json")));
    }

    void quantizationTable() {
        TestWindow view;
        auto *w=view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        w->resize(1060,710);
        w->setProperty("page",4);
        QTRY_VERIFY(w->findChild<QObject *>("modelVariants"));
        const QStringList editions{"NEO-MAX", "NEO-MAX-MTP", "plusIQ-NEO-MAX-MTP", "plusIQ-TOOLS-NEO-MAX-MTP"};
        List files;
        for (int i=0; i<editions.size(); ++i) {
            const QString file="Example-9B-LongName-"+editions[i]+"-Q8_0.gguf";
            files << Map{{"rfilename",file},{"size",i ? 10739611872LL+i*8192 : 10481052960LL},
                         {"lfs",Map{{"sha256",digest(file)}}}};
        }
        files << Map{{"rfilename","mmproj-BF16.gguf"},{"size",123456789},{"lfs",Map{{"sha256",digest("vision")}}}};
        auto variants=parse({{"id","sample/Example-9B-NEO-IMATRIX-MAX-MTP-GGUF"},{"sha",QString(40,'a')},{"siblings",files}});
        QCOMPARE(variants.size(),4);
        const auto match=Match::language({36,0,0,true,true},variants);
        QVERIFY(match.value("ok").toBool());
        QCOMPARE(match.value("index").toInt(),0);
        auto local=variants.last().toMap();
        local["installed"]=true;
        variants.last()=local;
        QVERIFY(view.library.setProperty("variants",variants));
        view.library.showVariants();
        auto *popup=w->findChild<QObject *>("modelVariants");
        QTRY_VERIFY(popup->property("visible").toBool());
        QTRY_VERIFY(findVisual(w->contentItem(),"edition_tools_3"));
        const QStringList features{"regular","mtp","plusiq","tools"};
        for (int i=0; i<4; ++i) {
            QCOMPARE(variants[i].toMap().value("quant").toString(),QString("Q8_0"));
            QCOMPARE(variants[i].toMap().value("editionLabel").toString(),editions[i]);
            for (int j=0; j<4; ++j) {
                auto *cell=findVisual(w->contentItem(),"edition_"+features[j]+"_"+QString::number(i));
                QVERIFY(cell);
                const bool yes=j==0 ? i==0 : i>=j;
                QCOMPARE(cell->property("text").toString(),yes ? QString("✓") : QString("—"));
                if (yes) {
                    const QColor ink=cell->property("color").value<QColor>();
                    QVERIFY(ink.green()>ink.red() && ink.green()>ink.blue());
                }
            }
            auto *badge=findVisual(w->contentItem(),"downloadBadge"+QString::number(i));
            QVERIFY(badge);
            QCOMPARE(badge->isVisible(),i==3);
        }
        auto *last=findVisual(w->contentItem(),"quantizationRow3");
        QVERIFY(last && QMetaObject::invokeMethod(last,"clicked"));
        auto *selected=findVisual(w->contentItem(),"selectedWeightFile");
        QVERIFY(selected && selected->property("text").toString().contains("plusIQ-TOOLS"));
        auto *download=findVisual(w->contentItem(),"startDownload");
        QVERIFY(download && !download->isEnabled());
        QCOMPARE(download->property("text").toString(),QString("已下载"));
        QVERIFY(!view.library.transfer.busy());
        if (const auto shots=qEnvironmentVariable("STUDIO_CATALOG_SHOTS"); !shots.isEmpty()) {
            for (const auto &mode : {"light","dark"}) {
                view.studio.setViewOption("appearance",mode);
                QTest::qWait(160);
                QVERIFY(w->grabWindow().save(shots+"/editions-"+mode+".png"));
            }
            view.studio.setViewOption("appearance","system");
        }
        QVERIFY(popup->property("height").toInt() <= w->height());
    }

    void imageQueueColumns() {
        TestWindow view;
        auto *w = view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        w->setProperty("imageMode", true);
        w->setProperty("page", 0);
        auto *root = w->contentItem();
        QTRY_VERIFY(findVisual(root, "imageQueue"));
        List rows;
        for (int i = 0; i < 4; ++i) {
            Map entry{{"model", Map{{"name", "Example"}}},
                      {"prompt", i % 2 ? QString("长提示词").repeated(70) : QString("白瓷茶壶")},
                      {"width", i % 2 ? 1024 : 768}, {"height", 1024}, {"queuedAt", 0}};
            if (i == 0 || i == 1 || i == 3) {
                entry["url"] = "qrc:/resources/icons/folder-blue.svg";
                entry["date"] = "2026-01-01 11:30:00";
                entry["seconds"] = i == 0 ? 27.1 : 91.2;
            }
            rows << entry;
        }
        auto &pictures = view.studio.images;
        QVERIFY(pictures.setProperty("jobs", rows));
        qreal previousPromptWidth = 0;
        for (int width : {1260, 1060, 1500}) {
            w->resize(width, 890);
            auto *prompt = findVisual(root, "queuePromptHeader");
            QVERIFY(prompt);
            QTRY_VERIFY(prompt->width() > 0 && prompt->width() != previousPromptWidth);
            previousPromptWidth = prompt->width();
            QTRY_VERIFY(findVisual(root, "queueAction3"));
            QTRY_VERIFY(findVisual(root, "queuePrompt1") && findVisual(root, "queuePrompt1")->property("truncated").toBool());
            for (const QString prefix : {"queuePrompt", "queueSize", "queueTime", "queueAction"}) {
                auto *header = findVisual(root, prefix + "Header");
                QTRY_VERIFY2(header && header->isVisible() && header->width() > 0, qPrintable(prefix));
                for (int i = 0; i < rows.size(); ++i) {
                    auto *cell = findVisual(root, prefix + QString::number(i));
                    QVERIFY(cell);
                    QTRY_COMPARE(cell->mapToScene({0,0}).x(), header->mapToScene({0,0}).x());
                    QCOMPARE(cell->width(), header->width());
                }
            }
            if (const auto shots = qEnvironmentVariable("STUDIO_CATALOG_SHOTS"); !shots.isEmpty()) {
                view.studio.setViewOption("appearance", width == 1260 ? "dark" : "light");
                QTest::qWait(150);
                QVERIFY(w->grabWindow().save(shots + "/queue-" + QString::number(width) + ".png"));
            }
        }
        view.studio.setViewOption("appearance", "system");
        QVERIFY(pictures.setProperty("jobs", List{}));
        QTRY_VERIFY(!findVisual(root, "queueSizeHeader")->isVisible());
    }
    void imageServiceHeader() {
        TestWindow view;
        auto *w = view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        w->resize(1060,710);
        w->setProperty("page",0);
        auto *power = findVisual(w->contentItem(),"imagePower");
        QVERIFY(power && !power->isVisible());
        w->setProperty("imageMode",true);
        QTRY_VERIFY(power->isVisible() && power->isEnabled());
        auto *port = findVisual(w->contentItem(),"imagePort");
        auto *lan = findVisual(w->contentItem(),"imageLan");
        QVERIFY(port && lan && !lan->property("checked").toBool());
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost,0));
        port->setProperty("text",QString::number(probe.serverPort()));
        probe.close();
        QVERIFY(QMetaObject::invokeMethod(power,"clicked"));
        QTRY_VERIFY(view.studio.images.listening());
        QCOMPARE(power->property("text").toString(),QString("停止服务"));
        QVERIFY(w->property("off").toBool());
        QVERIFY(QMetaObject::invokeMethod(power,"clicked"));
        QTRY_VERIFY(!view.studio.images.listening());
        QCOMPARE(power->property("text").toString(),QString("启动服务"));
        if (const auto shots = qEnvironmentVariable("STUDIO_CATALOG_SHOTS"); !shots.isEmpty()) {
            for (const auto &mode : {"light","dark"}) {
                view.studio.setViewOption("appearance", mode);
                QTest::qWait(180);
                QVERIFY(w->grabWindow().save(shots+"/overview-"+mode+".png"));
            }
            view.studio.setViewOption("appearance","system");
        }
        w->setProperty("imageMode",false);
        QVERIFY(!power->isVisible());
    }
    void imageDependencies() {
        TestWindow view;
        auto *w = view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        w->resize(1060,710);
        w->setProperty("imageMode",true);
        w->setProperty("page",4);
        QTRY_VERIFY(findVisual(w->contentItem(),"imageSearch"));
        auto &pic = view.studio.images;
        auto &cache = static_cast<Discovery *>(pic.feed())->versions.cache;
        const QString repo = "Example/Qwen-Image-2.1-Quantized";
        auto entry = [](QString origin,QString file,qint64 size) {
            return Map{{"repo",origin},{"file",file},{"url","https://example.invalid/" + origin + "/" + file},
                       {"rel","models/images/" + origin + "/0123456789ab/" + file},
                       {"size",size},{"sha256",QString::fromLatin1(QCryptographicHash::hash(
                           QByteArray("sample"),QCryptographicHash::Sha256).toHex())}};
        };
        auto main = entry(repo,"qwen-image-2.1-Q8_0.gguf",7687183136LL);
        auto other = entry(repo,"qwen-image-2.1-Q4_0.gguf",4187593114LL);
        auto enc = entry("Qwen/Qwen3-VL-8B-Instruct-GGUF","Qwen3VL-8B-Instruct-Q4_K_M.gguf",5027784800LL);
        auto vae = entry("Comfy-Org/Qwen-Image-2.1","vae/qwen_image_2.1_vae_bf16.safetensors",675509688);
        auto put = [&](const Map &m) {
            cache.insert(m["repo"].toString(),new VersionCache::Manifest{{},List{m},{}});
        };
        put(enc);
        put(vae);
        auto *picker = w->findChild<QObject *>("imageVersions");
        auto *prompt = w->findChild<QObject *>("imageDependencies");
        QVERIFY(picker && prompt);
        auto click = [&](QString name) {
            auto *btn = findVisual(w->contentItem(),name);
            QVERIFY(btn && btn->isEnabled() && btn->isVisible());
            QVERIFY(QMetaObject::invokeMethod(btn,"clicked"));
        };
        auto selected = [&] { return picker->property("chosen").value<QJSValue>().toVariant().toList(); };
        pic.setProperty("candidates", List{other, main});
        emit pic.inspected(repo);
        QTRY_COMPARE(selected().size(),3);
        QVERIFY(!prompt->property("visible").toBool());
        QCOMPARE(picker->property("bundledBytes").toDouble(),5703294488.);
        if (!qEnvironmentVariable("STUDIO_CATALOG_SHOTS").isEmpty()) {
            QTest::qWait(150);
            QVERIFY(w->grabWindow().save(qEnvironmentVariable("STUDIO_CATALOG_SHOTS") + "/auto-files.png"));
        }
        click("showImageDependencies");
        QTRY_VERIFY(prompt->property("visible").toBool());
        QCOMPARE(selected().first().toMap()["file"],main["file"]);
        QCOMPARE(picker->property("extraBytes").toDouble(),0.);
        const auto folder = qEnvironmentVariable("STUDIO_CATALOG_SHOTS");
        if (!folder.isEmpty()) {
            QTest::qWait(150);
            QVERIFY(w->grabWindow().save(folder + "/dependencies.png"));
        }
        click("weightsOnly");
        QCOMPARE(selected().size(),1);
        QVERIFY(pic.downloads().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(picker,"pick",Q_ARG(QVariant,QVariant(1))));
        QTRY_COMPARE(selected().size(),3);
        QVERIFY(!prompt->property("visible").toBool());
        QCOMPARE(selected().first().toMap()["file"],other["file"]);
        QVERIFY(pic.downloads().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(picker,"pick",Q_ARG(QVariant,QVariant(2))));
        QVERIFY(QMetaObject::invokeMethod(picker,"pick",Q_ARG(QVariant,QVariant(0))));
        QTest::qWait(50);
        QVERIFY(!prompt->property("visible").toBool());
        QVERIFY(selected().isEmpty());
        QVERIFY(pic.suggest(repo,"mlx").isEmpty());
        QCOMPARE(pic.suggest(repo,"sd")["kind"],"qwen21");
        // Exercise the real resumable transfer path using small, fully staged offline fixtures.
        QVERIFY(QDir().mkpath(path("cache/downloads")));
        enc["size"] = vae["size"] = main["size"] = 6;
        put(enc);
        put(vae);
        const List batch{main,enc,vae};
        auto cleanup = qScopeGuard([&] {
            QFile::remove(path("config/pictures.json"));
            for (auto v : batch) QFile::remove(path(v.toMap()["rel"].toString()));
            pic.scan();
        });
        for (auto v : batch) {
            QFile f(path("cache/downloads/" + digest("image:" + v.toMap()["url"].toString()) + ".part"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write("sample"),6);
        }
        pic.setProperty("candidates",List{main});
        emit pic.inspected(repo);
        QTRY_COMPARE(selected().size(),3);
        QVERIFY(!prompt->property("visible").toBool());
        click("imageDownload");
        QTRY_VERIFY(pic.downloads().isEmpty());
        for (auto v : batch) QVERIFY(QFileInfo::exists(path(v.toMap()["rel"].toString())));
        const auto configured = pic.selectedProfile();
        QCOMPARE(configured["model"], main["rel"]);
        QCOMPARE(configured["kind"], "qwen21");
        QCOMPARE(configured["engine"], "sd");
        QCOMPARE(configured["encoder"], enc["rel"]);
        QCOMPARE(configured["vae"], vae["rel"]);
        QCOMPARE(configured["steps"], 35);
        QVERIFY(pic.validate(configured).isEmpty());
        auto suggestion = pic.suggest(main["rel"].toString(),"sd");
        QCOMPARE(suggestion["encoder"],enc["rel"]);
        QCOMPARE(suggestion["vae"],vae["rel"]);
        emit pic.inspected(repo);
        QTRY_COMPARE(picker->property("reuseBytes").toInt(),12);
        QCOMPARE(selected().size(),1);
        QVERIFY(picker->property("allLocal").toBool());
        auto *downloaded=findVisual(w->contentItem(),"imageDownload");
        QVERIFY(downloaded && !downloaded->isEnabled());
        QCOMPARE(downloaded->property("text").toString(),QString("已下载"));
        QVERIFY(!prompt->property("visible").toBool());
        QFile corrupt(path(enc["rel"].toString()));
        QVERIFY(corrupt.open(QIODevice::WriteOnly));
        QCOMPARE(corrupt.write("broken"),6);
        corrupt.close();
        click("matchImageVersion");
        QTRY_VERIFY(prompt->property("visible").toBool());
        QVERIFY(picker->property("unresolved").toBool());
        QVERIFY(!pic.suggest(main["rel"].toString(),"sd").contains("encoder"));
        QCOMPARE(picker->property("reuseBytes").toInt(),6);
        QCOMPARE(selected().size(),1);
        QVERIFY(pic.downloads().isEmpty());
        click("skipDependencies");
        const QString bundle = "Example/Z-Image-Turbo";
        const auto base = entry(bundle,"model-Q5_K.gguf",1073741824);
        const auto text = entry(bundle,"text_encoders/qwen_3_4b.safetensors",10485760);
        const auto decoder = entry(bundle,"vae/ae.safetensors",1048576);
        pic.setProperty("candidates",List{base,text,decoder});
        emit pic.inspected(bundle);
        QTRY_COMPARE(selected().size(),3);
        QVERIFY(!prompt->property("visible").toBool());
        QCOMPARE(picker->property("bundledBytes").toInt(),11534336);
        QVERIFY(pic.downloads().isEmpty());
        auto forged = enc;
        forged["url"] = "https://example.invalid/not-approved";
        pic.download({forged});
        QVERIFY(pic.downloads().isEmpty());
        QCOMPARE(pic.prepareDependencies(decoder),0);
    }

    void catalogMatching() {
        TestWindow view;
        auto *w = view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        w->resize(1060,710);
        w->setProperty("page",4);
        QTRY_VERIFY(findVisual(w->contentItem(),"search"));
        auto *button = findVisual(w->contentItem(),"aiMatch");
        QVERIFY(button && button->isVisible() && button->isEnabled());
        auto *feed = static_cast<Discovery *>(view.library.feed());
        feed->leave();
        const QString repo = "example/Generic-GGUF";
        const List rows{Map{{"repo",repo},{"downloads",100},{"kind","GGUF"}}};
        view.library.setProperty("results",rows);
        const List files{Map{{"role","weight"},{"size",104857600}}};
        const List variants{Map{{"repo",repo},{"quant","LoRA"},{"files",files},{"bytes",512},{"parts",1}},
                            Map{{"repo",repo},{"quant","Q6_K"},{"files",files},{"bytes",104857600},{"parts",1}}};
        feed->versions.cache.insert(repo,new VersionCache::Manifest{{},variants,{}});
        QVERIFY(QMetaObject::invokeMethod(button,"clicked"));
        auto *picker = w->findChild<QObject *>("modelVariants");
        QVERIFY(picker);
        QTRY_VERIFY(picker->property("visible").toBool());
        QCOMPARE(picker->property("selected").toInt(),1);
        QCOMPARE(picker->property("compared").toInt(),1);
        QVERIFY(!view.library.transfer.busy());
        QMetaObject::invokeMethod(picker,"close");
        w->setProperty("imageMode",true);
        QTRY_VERIFY(findVisual(w->contentItem(),"imageSearch"));
        auto &pic = view.studio.images;
        auto *images = static_cast<Discovery *>(pic.feed());
        images->leave();
        pic.setProperty("results",rows);
        const List choices{Map{{"repo",repo},{"file","extra-LoRA.gguf"},{"size",512},{"url","a"}},
                           Map{{"repo",repo},{"file","main.Q4_K.gguf"},{"size",104857600},{"url","b"}}};
        images->versions.cache.insert(repo,new VersionCache::Manifest{{},choices,{}});
        QVERIFY(QMetaObject::invokeMethod(button,"clicked"));
        auto *versions = w->findChild<QObject *>("imageVersions");
        QVERIFY(versions);
        QTRY_VERIFY(versions->property("visible").toBool());
        QCOMPARE(versions->property("chosen").value<QJSValue>().toVariant().toList(),List{choices.last()});
        QMetaObject::invokeMethod(versions,"close");
        w->setProperty("page",7);
        QTRY_VERIFY(w->findChild<QObject *>("imageTools"));
        for (bool picture : {true,false}) {
            w->setProperty("imageMode",picture);
            QTRY_VERIFY(button->isEnabled());
            QVERIFY(QMetaObject::invokeMethod(button,"clicked"));
            QTRY_VERIFY(findVisual(w->contentItem(),"confirmAccept"));
            auto *cancel = findVisual(w->contentItem(),"confirmCancel");
            QVERIFY(cancel && QMetaObject::invokeMethod(cancel,"clicked"));
        }
        QVERIFY(!view.tools.property("busy").toBool());
        QVERIFY(!w->property("anyDirty").toBool());
    }

    void genericDownloadPreview() {
        const auto original = settings();
        auto restore = qScopeGuard([&] { write("config/settings.json", original); });
        auto demo = original;
        demo["models"] = "models";
        QVERIFY(write("config/settings.json", demo));
        TestWindow view;
        auto *window = view.window();
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        window->resize(1060,710);
        window->setProperty("page",4);
        QTRY_VERIFY(findVisual(window->contentItem(),"search"));
        auto *term = findVisual(window->contentItem(),"search");
        QVERIFY(term->property("text").toString().isEmpty());
        term->setProperty("text","example/Document-Vision-GGUF");
        List list;
        const QList<QPair<QString,int>> weights{{"Q4_K_M",547314592}, {"Q5_K_M",595426208},
            {"Q6_K",646544800}, {"Q8_0",833590560}, {"F16",1557660960}, {"BF16",1557660960}};
        const List projectors{Map{{"path","example/Document-Vision-GGUF/mmproj-f16.gguf"},
                                  {"role","vision"},{"size",207346624}}};
        for (const auto &[quant, bytes] : weights)
            list << Map{{"family",""},{"repo","example/Document-Vision-GGUF"},{"id",quant},{"projectors",projectors},
                        {"quant",quant},{"parts",1},{"bytes",bytes},
                        {"image",true},{"files",List{Map{{"size",bytes},{"role","weight"}}, projectors.first()}}};
        QVERIFY(view.library.setProperty("variants",list));
        view.library.showVariants();
        auto *popup = window->findChild<QObject *>("modelVariants");
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("visible").toBool());
        QTRY_VERIFY(popup->property("vision").toBool());
        auto *option = findVisual(window->contentItem(),"downloadVision");
        QVERIFY(option && option->isEnabled());
        auto *recommend = findVisual(window->contentItem(),"matchLanguageVersion");
        QVERIFY(recommend && recommend->isEnabled());
        popup->setProperty("vision",false);
        QVERIFY(QMetaObject::invokeMethod(recommend,"clicked"));
        QCOMPARE(popup->property("selected").toInt(),3);
        QVERIFY(popup->property("vision").toBool());
        auto *download = findVisual(window->contentItem(),"startDownload");
        QVERIFY(download && download->isEnabled());
        QVERIFY(popup->property("height").toInt() <= window->height());
        QVERIFY(!view.library.transfer.busy());
        if (qEnvironmentVariableIsSet("LLM_STUDIO_TEST_SHOTS")) {
            QTest::qWait(250);
            QVERIFY(window->grabWindow().save(qEnvironmentVariable("LLM_STUDIO_TEST_SHOTS") + "/download.png"));
        }
    }

    void interfaceLanguage() {
        const auto original = read("config/settings.json");
        auto restore = qScopeGuard([&] { write("config/settings.json", original); });
        auto demo = original;
        demo["language"] = "zh-CN";
        demo["modelDownloadProxy"] = false;
        QVERIFY(write("config/settings.json", demo));
        TestWindow view;
        UiLanguage language(view.studio, view.engine);
        auto *root = view.window();
        QVERIFY(root && QTest::qWaitForWindowExposed(root));
        root->setProperty("page", 6);
        QTRY_VERIFY(findVisual(root->contentItem(), "languageSelector"));
        auto select = [&] (int i) {
            return QMetaObject::invokeMethod(findVisual(root->contentItem(), "languageSelector"), "pick", Q_ARG(int, i));
        };
        auto title = [&] {
            return root->property("pages").value<QJSValue>().property(6).toString();
        };
        QCOMPARE(title(), QString("偏好设置"));
        QVERIFY(select(2));
        QTRY_COMPARE(title(), QString("Preferences"));
        demo["language"] = "en-US";
        QCOMPARE(read("config/settings.json"), demo);
        QCOMPARE(QCoreApplication::translate("Status", "下载中"), QString("Downloading"));
        QCOMPARE(QCoreApplication::translate("Status", "已添加 12 页"), QString("Added 12 pages"));
        QCOMPARE(QCoreApplication::translate("Status", "示例模型"), QString("示例模型"));
        const auto dir = qEnvironmentVariable("MODELISLE_UI_CAPTURES");
        if (!dir.isEmpty()) {
            for (int i = 0; i < root->property("pageCount").toInt(); ++i) {
                root->setProperty("page", i);
                QTest::qWait(400);
                QVERIFY(root->grabWindow().save(dir + "/" + QString::number(i) + ".png"));
            }
            root->setProperty("page", 6);
            QTRY_VERIFY(findVisual(root->contentItem(), "languageSelector"));
        }
        QVERIFY(!view.studio.setLanguage("invalid"));
        QCOMPARE(read("config/settings.json"), demo);
        QVERIFY(select(1));
        QTRY_COMPARE(title(), QString("偏好设置"));
        QCOMPARE(QCoreApplication::translate("Status", "下载中"), QString("下载中"));
        QVERIFY(select(0));
        QCOMPARE(read("config/settings.json").value("language").toString(), QString("auto"));
        QCOMPARE(title(), Language::chinese() ? QString("偏好设置") : QString("Preferences"));
    }

    void workspacePage() {
        QTemporaryDir destination;
        QVERIFY(destination.isValid());
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,fixture.path()+"/test-prefs");
        TestWindow view;
        auto *window = view.window();
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        window->resize(1060,710);
        window->setProperty("page",6);
        QTest::qWait(300);
        auto *button=findVisual(window->contentItem(),"selectWorkspace");
        QVERIFY(button && button->isVisible());
        auto *dialog=window->findChild<QObject *>("workspaceDialog");
        QVERIFY(dialog);
        auto dir=qEnvironmentVariable("LLM_STUDIO_TEST_SHOTS");
        if (!dir.isEmpty()) QVERIFY(window->grabWindow().save(dir+"/workspace.png"));
        QVERIFY(QMetaObject::invokeMethod(dialog,"choose",Q_ARG(QVariant,QVariant(QUrl::fromLocalFile(destination.path())))));
        QTRY_VERIFY(dialog->property("visible").toBool());
        QCOMPARE(dialog->property("phase").toString(),QString("choose"));
        QVERIFY(QMetaObject::invokeMethod(dialog,"apply",Q_ARG(QVariant,QVariant(true))));
        QTRY_VERIFY_WITH_TIMEOUT(dialog->property("phase").toString()!="copy",5000);
        QVERIFY2(dialog->property("phase").toString()=="done",qPrintable(dialog->property("error").toString()));
        QCOMPARE(savedHome(),QDir(destination.path()).canonicalPath());
        QVERIFY(QFileInfo::exists(path("config/settings.json")));
        QVERIFY(QFileInfo::exists(destination.path()+"/config/settings.json"));
        QSettings(QSettings::IniFormat,QSettings::UserScope,"Local","LLM Studio").remove("workspace/root");
    }
    void dragTitleBar() {
        TestWindow view;
        auto *window = view.window();
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        // Reproduce the macOS title bar inset even on the offscreen platform.
        if (QGuiApplication::platformName() == "offscreen") {
            if (window->metaObject()->indexOfProperty("topPadding") < 0)
                QSKIP("This Qt version has no ApplicationWindow safe-area padding");
            QVERIFY(window->setProperty("topPadding", 28));
        }
        QTest::qWait(120);
        const int inset = window->property("topPadding").toInt();
        qInfo() << QGuiApplication::platformName() << "title bar inset" << inset;
        const QPoint origin = window->position();
        const QPoint delta(32, 19);
        for (QPoint pos :
             {QPoint(408, 15), QPoint(128, inset + 19), QPoint(262, inset + 32), QPoint(620, inset + 41)}) {
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, pos);
            QTest::mouseMove(window, pos + delta, 20);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier,
                                window->mapFromGlobal(origin + pos + delta));
            QTRY_COMPARE_WITH_TIMEOUT(window->position(), origin + delta, 800);
            qInfo() << "Drag at" << pos << "moved window by" << window->position() - origin;
            window->setPosition(origin);
            QTRY_COMPARE_WITH_TIMEOUT(window->position(), origin, 800);
        }
        window->setProperty("page", 3);
        QTest::qWait(60);
        auto *button = window->findChild<QQuickItem *>("addModelButton");
        QVERIFY(button && button->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          button->mapToScene(button->boundingRect().center()).toPoint());
        QTRY_COMPARE(window->property("page").toInt(), 4);
        QCOMPARE(window->position(), origin);
    }

    void usageDialog() {
        QVERIFY(QDir().mkpath(path("run/usage")));
        Map hours;
        const auto today = QDate::currentDate().toString(Qt::ISODate);
        hours[today + "T08"] = List{2430000, 105000, 2200000, 8};
        hours[today + "T16"] = List{1300000, 48000, 1000000, 5};
        QVERIFY(write("run/usage/splash.json", {{"hours", hours}}));
        TestWindow view;
        auto *window = view.window();
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QTest::qWait(180);
        auto dialog = window->findChild<QObject *>("usageDialog");
        QVERIFY(dialog);
        auto capture = [window](QString name) {
            if (qEnvironmentVariableIsSet("LLM_STUDIO_TEST_SHOTS"))
                QVERIFY(window->grabWindow().save(qEnvironmentVariable("LLM_STUDIO_TEST_SHOTS") + "/" + name +
                                                  ".png"));
        };
        auto *average = window->findChild<QQuickItem *>("sessionAverage");
        QVERIFY(average);
        auto *live = window->findChild<QQuickItem *>("liveRate");
        QVERIFY(live);
        QVERIFY(view.studio.setProperty("state", "running"));
        QVERIFY(view.studio.setProperty("metrics", Map{{"average", 163.58}, {"speed", 170.3}}));
        QTRY_COMPARE(live->property("text").toString(), QString("170.3"));
        QTRY_VERIFY(average->property("text").toString().contains("163.6"));
        capture("dashboard");
        QVERIFY(view.studio.setProperty("metrics", Map{{"average", 163.58}, {"speed", 0.0}}));
        QTRY_COMPARE(live->property("text").toString(), QString("空闲"));
        QVERIFY(average->property("text").toString().contains("163.6"));
        for (int i = 0; i < 3; i++) {
            auto *button = findVisual(window->contentItem(), "usage" + QString::number(i));
            QVERIFY(button && button->isVisible());
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              button->mapToScene(button->boundingRect().center()).toPoint());
            QTRY_VERIFY(dialog->property("visible").toBool());
            QCOMPARE(dialog->property("period").toInt(), i);
            QCOMPARE(dialog->property("report").toMap()["total"].toLongLong(), 3883000);
            QTest::qWait(190);
            capture("period" + QString::number(i));
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!dialog->property("visible").toBool());
        }
        window->resize(1060, 710);
        QTest::qWait(160);
        capture("compact");
    }

    void savedViewOptions() {
        const auto prefs = settings();
        {
            TestWindow view;
            auto *window = view.window();
            QVERIFY(window && QTest::qWaitForWindowExposed(window));
            auto *scale = window->findChild<QQuickItem *>("speedScale");
            auto *swap = window->findChild<QQuickItem *>("metricSelector");
            auto *plot = window->findChild<QQuickItem *>("performance");
            QVERIFY(scale && swap && plot);
            auto click = [window](QQuickItem *item) {
                QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                                  item->mapToScene(item->boundingRect().center()).toPoint());
            };
            click(scale);
            QTRY_COMPARE(plot->property("minutes").toInt(), 5);
            click(swap);
            QTRY_VERIFY(plot->property("prefill").toBool());
            window->setProperty("page", 2);
            QTest::qWait(100);
            auto *follow = window->findChild<QQuickItem *>("followLogsSwitch");
            QVERIFY(follow);
            click(follow);
            view.studio.setViewOption("logWarningsOnly", true);
            window->setProperty("page", 0);
            QTest::qWait(120);
            plot = window->findChild<QQuickItem *>("performance");
            QVERIFY(plot);
            QCOMPARE(plot->property("minutes").toInt(), 5);
            QVERIFY(plot->property("prefill").toBool());
        }
        TestWindow reopened;
        auto *window = reopened.window();
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *plot = window->findChild<QQuickItem *>("performance");
        QVERIFY(plot);
        QCOMPARE(plot->property("minutes").toInt(), 5);
        QVERIFY(plot->property("prefill").toBool());
        window->setProperty("page", 2);
        QTest::qWait(100);
        auto *follow = window->findChild<QQuickItem *>("followLogs");
        auto *filter = window->findChild<QQuickItem *>("logFilter");
        QVERIFY(follow && filter);
        QVERIFY(!follow->property("value").toBool());
        QCOMPARE(filter->property("value").toString(), QString("警告与错误"));
        QCOMPARE(settings(), prefs);
    }

    void appearanceModes() {
        TestWindow view;
        auto *w = view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        const auto shots = qEnvironmentVariable("LLM_STUDIO_TEST_SHOTS");
        w->setProperty("page", 6);
        QTRY_VERIFY(findVisual(w->contentItem(), "appearanceSelector"));
        auto *selector = findVisual(w->contentItem(), "appearanceSelector");
        auto pick = [&](int i) {
            QVERIFY(QMetaObject::invokeMethod(selector, "pick", Q_ARG(int, i)));
        };
        auto *darkCard = findVisual(w->contentItem(), "theme-dark");
        QVERIFY(darkCard);
        QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier,
                          darkCard->mapToScene(darkCard->boundingRect().center()).toPoint());
        QTRY_VERIFY(w->property("darkMode").toBool());
        QCOMPARE(read("config/interface.json").value("appearance").toString(), QString("dark"));
        {
            TestWindow reopened;
            QVERIFY(reopened.window() && reopened.window()->property("darkMode").toBool());
        }
        pick(1);
        QTRY_VERIFY(!w->property("darkMode").toBool());
        view.studio.setViewOption("appearance", "invalid");
        QCOMPARE(w->property("appearance").toString(), QString("light"));
        pick(0);
        QCOMPARE(w->property("darkMode").toBool(), QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
        if (!shots.isEmpty()) {
            for (QString mode : {"light", "dark"}) {
                view.studio.setViewOption("appearance", mode);
                for (int page = 0; page < w->property("pageCount").toInt(); ++page) {
                    w->setProperty("page", page);
                    QTest::qWait(160);
                    QVERIFY(w->grabWindow().save(shots + "/" + mode + QString::number(page) + ".png"));
                }
            }
            view.studio.setViewOption("appearance", "system");
        }
    }

    void livePowerCurve() {
        TestWindow view;
        auto *w = view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        w->setProperty("page", 8);
        QTRY_VERIFY(findVisual(w->contentItem(), "livePowerCurve"));
        auto *curve = findVisual(w->contentItem(), "livePowerCurve");
        auto *page = findVisual(w->contentItem(), "energyPage");
        QVERIFY(page);
        Map live{{"systemW",44.}, {"systemBaselineW",18.5}, {"watts",25.5}};
        Map data{{"ids",List{"demo"}}, {"running","demo"}, {"sessionId","test"}, {"live",live}};
        QVERIFY(view.studio.setProperty("energy", data));
        QTRY_VERIFY(curve->property("machine").toBool() && !curve->property("inference").toBool());
        QCOMPARE(findVisual(w->contentItem(), "modelWatts")->property("text").toString(), QString("25.5 W"));
        page->setProperty("scope",2);
        QTRY_VERIFY(!curve->property("machine").toBool() && curve->property("inference").toBool());
        page->setProperty("scope",0);
        live.remove("systemBaselineW");
        data["live"] = live;
        QVERIFY(view.studio.setProperty("energy", data));
        QTRY_VERIFY(curve->property("machine").toBool() && curve->property("inference").toBool());
    }

    void lightDropdownOnDarkSystem() {
        const auto original = QGuiApplication::palette();
        const auto restore = qScopeGuard([&] { QGuiApplication::setPalette(original); });
        auto dark = original;
        dark.setColor(QPalette::Window, QColor("#1b1b1b"));
        dark.setColor(QPalette::Button, QColor("#1b1b1b"));
        dark.setColor(QPalette::ButtonText, Qt::white);
        dark.setColor(QPalette::Text, Qt::white);
        QGuiApplication::setPalette(dark);
        TestWindow view;
        view.studio.setViewOption("appearance", "light");
        const auto reset = qScopeGuard([&] { view.studio.setViewOption("appearance", "system"); });
        auto *window = view.window();
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        window->setProperty("page", 2);
        auto item = [window](QString name) {
            return findVisual(window->contentItem(), "logFilterChoice" + name);
        };
        auto click = [window](QQuickItem *target) {
            QVERIFY(target && target->isVisible());
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              target->mapToScene(target->boundingRect().center()).toPoint());
        };
        QTRY_VERIFY(item(""));
        auto *choice = item("");
        const int selected = choice->property("currentIndex").toInt();
        const int other = 1 - selected;
        click(choice);
        QTRY_VERIFY(item("Surface") && item("Surface")->isVisible());
        QCOMPARE(item("Surface")->property("color").value<QColor>(), QColor(Qt::white));
        QVERIFY(item("Surface")->property("radius").toReal() > 0);
        auto *row = item("Entry" + QString::number(selected));
        QVERIFY(row && row->property("selected").toBool());
        auto *background = row->property("background").value<QQuickItem *>();
        auto *caption = row->property("contentItem").value<QQuickItem *>();
        QVERIFY(background && caption);
        QVERIFY(background->property("color").value<QColor>().lightnessF() > 0.90);
        QVERIFY(caption->property("color").value<QColor>().lightnessF() < 0.55);
        if (qEnvironmentVariableIsSet("LLM_STUDIO_TEST_SHOTS")) {
            QTest::qWait(200);
            QVERIFY(
                window->grabWindow().save(qEnvironmentVariable("LLM_STUDIO_TEST_SHOTS") + "/log-menu.png"));
        }
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!choice->property("down").toBool());
        QCOMPARE(choice->property("currentIndex").toInt(), selected);
        click(choice);
        QTRY_VERIFY(item("Entry" + QString::number(other)));
        click(item("Entry" + QString::number(other)));
        QTRY_COMPARE(choice->property("currentIndex").toInt(), other);
        click(choice);
        QTest::keyClick(window, other == 1 ? Qt::Key_Up : Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(choice->property("currentIndex").toInt(), selected);
    }

    void energyPage() {
        QVERIFY(QDir().mkpath(path("run/energy")));
        const QString id = "splash-333-123-4";
        Map days;
        for (int i = 0; i < 7; ++i)
            days[QDate::currentDate().addDays(-i).toString(Qt::ISODate)] =
                Map{{"systemWh", 8.0 + i % 4}, {"systemSeconds", 348},
                    {"cpuWh", 0.2},     {"gpuWh", 3.0 + i % 3}, {"seconds", 348},
                    {"activeSec", 264}, {"input", 2000},        {"output", 9800}};
        QVERIFY(write("run/energy/" + id + ".json",
                      {{"version", 1},
                       {"id", id},
                       {"engine", "splash"},
                       {"model", "a"},
                       {"label", "Qwen4-35B-A3B · UD-Q4_K_M · SC117"},
                       {"days", days},
                       {"firstMs", QDateTime::currentDateTime().addDays(-6).toMSecsSinceEpoch()},
                       {"timeMs", QDateTime::currentMSecsSinceEpoch()},
                       {"live", Map{{"watts", 123}}},
                       {"finished", true}}));
        TestWindow view;
        auto *window = view.window();
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto click = [window](QQuickItem *item) {
            QVERIFY(item && item->isVisible());
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              item->mapToScene(item->boundingRect().center()).toPoint());
        };
        QTest::qWait(160);
        click(window->findChild<QQuickItem *>("powerSummary"));
        QTRY_COMPARE(window->property("page").toInt(), 8);
        QTest::qWait(250);
        auto *current = window->findChild<QQuickItem *>("modelWatts");
        auto *total = window->findChild<QQuickItem *>("sessionEnergy");
        auto *edit = window->findChild<QQuickItem *>("editTariff");
        auto *trend = window->findChild<QQuickItem *>("energyTrend");
        QVERIFY(current && total && edit && trend && trend->height() >= 132);
        QCOMPARE(current->property("text").toString(), QString("—"));
        QCOMPARE(total->property("text").toString(), QString("28.40 Wh"));
        auto *mode = window->findChild<QQuickItem *>("trendMode");
        auto *today = findVisual(window->contentItem(),"trendLabel6");
        QVERIFY(mode && today);
        QCOMPARE(today->property("text").toString(),QString("3.200 Wh"));
        auto toggle = [&](double x) {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              mode->mapToScene(QPointF(mode->width()*x,mode->height()/2)).toPoint());
        };
        toggle(.75);
        QTRY_COMPARE(mode->property("selected").toInt(),1);
        toggle(.25);
        QTRY_COMPARE(today->property("text").toString(),QString("3.200 Wh"));
        auto *choice = window->findChild<QQuickItem *>("energyModelChoice");
        QVERIFY(choice);
        window->setProperty("motion", true);
        click(choice);
        QTRY_VERIFY(findVisual(window->contentItem(), "energyModelChoiceEntry0"));
        auto *selected = findVisual(window->contentItem(), "energyModelChoiceEntry0");
        QVERIFY(selected->property("selected").toBool());
        QVERIFY(selected->width() > choice->width() - 20);
        QTest::qWait(160);
        if (qEnvironmentVariableIsSet("LLM_STUDIO_TEST_SHOTS")) {
            const auto dir = qEnvironmentVariable("LLM_STUDIO_TEST_SHOTS");
            auto image = window->grabWindow();
            const auto ratio = image.devicePixelRatio();
            const auto pos = choice->mapToScene(QPointF());
            QRectF box(pos.x() - 90, pos.y() - 17, choice->width() + 110,
                       choice->height() + selected->height() + 61);
            QVERIFY(image.copy(QRectF(box.topLeft() * ratio, box.size() * ratio).toAlignedRect())
                        .save(dir + "/energy-menu.png"));
        }
        click(selected);
        QTRY_VERIFY(!choice->property("down").toBool());
        click(edit);
        QTest::qWait(230);
        auto *price = findVisual(window->contentItem(),"energyPrice");
        auto *save = findVisual(window->contentItem(),"saveTariff");
        QVERIFY(price && price->isVisible() && save);
        QVERIFY(price->setProperty("text", "0.6"));
        click(save);
        QTRY_COMPARE(read("config/interface.json")["pricePerKWh"].toDouble(), 0.6);
        toggle(.75);
        QTRY_COMPARE(today->property("text").toString(),QString("¥0.0019"));
        auto *machine = findVisual(window->contentItem(),"machineLabel6");
        QVERIFY(machine);
        QTRY_COMPARE(machine->property("text").toString(),QString("¥0.0048"));
        toggle(.25);
        view.studio.setViewOption("pricePerKWh", -2.);
        QCOMPARE(read("config/interface.json")["pricePerKWh"].toDouble(), 0.6);
        if (qEnvironmentVariableIsSet("LLM_STUDIO_TEST_SHOTS")) {
            auto dir = qEnvironmentVariable("LLM_STUDIO_TEST_SHOTS");
            QTest::qWait(4900);
            QVERIFY(window->grabWindow().save(dir + "/energy.png"));
            window->resize(1060, 710);
            QVERIFY(window->setProperty("topPadding", 28));
            QTest::qWait(200);
            QVERIFY(window->grabWindow().save(dir + "/compactEnergy.png"));
        }
        TestWindow reopened;
        QVERIFY(reopened.window());
        QCOMPARE(reopened.studio.property("viewSettings").toMap()["pricePerKWh"].toDouble(), 0.6);
    }

    void priceAndChatDialogs() {
        TestWindow view;
        auto *w=view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        auto item=[&](QString name){ return findVisual(w->contentItem(),name); };
        auto press=[&](QString name){
            auto *b=item(name);
            QVERIFY2(b && b->isEnabled() && b->isVisible(),qPrintable(name));
            QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,b->mapToScene(b->boundingRect().center()).toPoint());
        };
        auto shot=[&](QString name) {
            auto dir=qEnvironmentVariable("LLM_STUDIO_DIALOG_SHOTS");
            if (!dir.isEmpty()) QVERIFY(w->grabWindow().save(dir+"/"+name+".png"));
        };
        w->setProperty("page",8);
        QTest::qWait(250);
        press("editTariff");
        QTest::qWait(250);
        auto *dialog=w->findChild<QObject *>("tariffDialog");
        QVERIFY(dialog && !dialog->property("timed").toBool());
        QVERIFY(item("energyPrice")->isVisible());
        item("energyPrice")->setProperty("text","0.27");
        press("saveTariff");
        QTest::qWait(150);
        QCOMPARE(item("rateValue")->property("text").toString(),QString("0.27"));
        shot("unified");
        press("editTariff");
        QTest::qWait(230);
        QVERIFY(dialog->setProperty("timed",true));
        QTest::qWait(80);
        QVERIFY(item("peakPrice") && item("valleyPrice"));
        QVERIFY(!item("saveTariff")->isEnabled());
        item("peakPrice")->setProperty("text","0.8");
        item("valleyPrice")->setProperty("text","0.3");
        QTest::qWait(80);
        shot("rates");
        press("saveTariff");
        QTRY_VERIFY(read("config/interface.json")["timeTariff"].toMap()["enabled"].toBool());
        auto *page=item("energyPage");
        QVERIFY(page);
        w->resize(1060,710);
        QTest::qWait(180);
        shot("timed");
        QCOMPARE(item("rateMode")->property("text").toString(),QString("峰谷电价"));
        page->setProperty("currentBand",88);
        QVERIFY(page->property("valleyNow").toBool());
        page->setProperty("currentBand",32);
        QVERIFY(!page->property("valleyNow").toBool());
        press("editTariff");
        QTest::qWait(230);
        QVERIFY(dialog->property("timed").toBool());
        dialog->setProperty("timed",false);
        QCOMPARE(item("energyPrice")->property("text").toString(),QString("0.27"));
        press("cancelTariff");
        QVERIFY(page->property("timed").toBool());
        QVariant cost;
        auto calculate=[&](Map bands){
            QVariant input=Map{{"seconds",60},{"wh",2000.},{"bands",bands}};
            QVERIFY(QMetaObject::invokeMethod(page,"cost",Q_RETURN_ARG(QVariant,cost),Q_ARG(QVariant,input)));
        };
        calculate({{"87",500},{"88",500},{"0",500},{"32",500}});
        QCOMPARE(cost.toString(),QString("¥1.10"));
        calculate({});
        QCOMPARE(cost.toString(),QString("缺少分时数据"));
        QVERIFY(!view.studio.setTariff(true,0,1.,.5,4,4));
        TestWindow reopened;
        QCOMPARE(reopened.studio.property("viewSettings").toMap()["timeTariff"].toMap()["start"].toInt(),88);
        QVERIFY(view.studio.setTariff(true,0,1.,0.,32,88));
        calculate({{"32",1500},{"88",500}});
        QCOMPARE(cost.toString(),QString("¥0.50"));
        QVERIFY(view.studio.setTariff(false,0.6,0,0,0,0));
        view.studio.setViewOption("pricePerKWh",0.6);
        calculate({});
        QCOMPARE(cost.toString(),QString("¥1.20"));
        w->setProperty("page",9);
        QTest::qWait(250);
        auto *chat=view.studio.chat();
        chat->setProperty("activeChat","test-chat");
        chat->setProperty("archives",List{Map{{"id","test-chat"},{"title","测试对话"}}});
        press("deleteChat");
        QTest::qWait(250);
        QVERIFY(item("confirmAccept"));
        QCOMPARE(item("confirmAccept")->property("text").toString(),QString("删除对话"));
        shot("delete");
        press("confirmCancel");
        QCOMPARE(chat->property("activeChat").toString(),QString("test-chat"));
        press("deleteChat");
        QTest::qWait(200);
        press("confirmAccept");
        QTRY_VERIFY(chat->property("activeChat").toString().isEmpty());
    }

    void cachePanel() {
        auto original = settings();
        auto local = original;
        local["active"] = "sample";
        local["cache"] = "cache/kv";
        auto restore = qScopeGuard([&] {
            write("config/settings.json", original);
            QFile::remove(path("config/models.json"));
        });
        QVERIFY(write("config/settings.json", local));
        Map model{{"id", "sample"},       {"family", "Qwen4-35B-A3B"},
                  {"quant", "UD-Q4_K_M"}, {"repo", "SC117/Qwen4-35B-A3B-abliterated-UD-GGUF"},
                  {"draft", "sample"},    {"files", List{Map{{"role", "vision"}}}}};
        QVERIFY(write("config/models.json", {{"models", List{model}}}));
        TestWindow view;
        auto *w = view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        auto click = [w](QQuickItem *item) {
            QVERIFY(item && item->isVisible() && item->isEnabled());
            QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier,
                              item->mapToScene(item->boundingRect().center()).toPoint());
        };
        auto capture = [w](QString name) {
            QTest::qWait(180);
            if (qEnvironmentVariableIsSet("LLM_STUDIO_TEST_SHOTS"))
                QVERIFY(w->grabWindow().save(qEnvironmentVariable("LLM_STUDIO_TEST_SHOTS") + "/" + name +
                                             ".png"));
        };
        QVERIFY(view.studio.setProperty("state", "running"));
        QVERIFY(view.studio.setProperty("metrics", Map{{"disk", 21526380544LL},
                                                       {"limit", 34359738368LL},
                                                       {"diskKv", 12041486336LL},
                                                       {"diskState", 9484894208LL},
                                                       {"available", 154872442880LL},
                                                       {"hourWrites", 6229721088LL},
                                                       {"writes", 6229721088LL},
                                                       {"writeBudget", 0},
                                                       {"promptTokens", 22395532},
                                                       {"hitRate", 0.993718},
                                                       {"reused", 22254848},
                                                       {"diskReused", 9857984}}));
        if (qEnvironmentVariableIsSet("LLM_STUDIO_TEST_SHOTS")) {
            auto metrics = view.studio.property("metrics").toMap();
            metrics.insert(Map{{"speed",124.0},{"average",108.5},{"memory",21474836480LL},{"pages",4096}});
            QVERIFY(view.studio.setProperty("metrics", metrics));
            auto *plot = findVisual(w->contentItem(), "performance");
            QVERIFY(plot);
            List samples;
            for (int i = 0; i <= 40; ++i)
                samples << (i < 4 || (i > 16 && i < 20) ? 0 : 124 + (i * 7 % 10) - (i * 11 % 20));
            plot->setProperty("values", samples);
        }
        capture("overview");
        click(findVisual(w->contentItem(), "manageCache"));
        QTRY_VERIFY(findVisual(w->contentItem(), "clearDiskCache"));
        QVERIFY(!findVisual(w->contentItem(), "clearDiskCache")->isEnabled());
        capture("cache");
        w->resize(1060, 710);
        w->setProperty("topPadding", 28);
        capture("cacheCompact");
        click(findVisual(w->contentItem(), "cacheSettings"));
        QTRY_COMPARE(w->property("page").toInt(), 1);
        capture("limits");
        auto *disk = findVisual(w->contentItem(), "maxCacheDisk");
        auto *writes = findVisual(w->contentItem(), "maxCacheDiskWrites");
        QVERIFY(disk && writes && disk->isVisible() && writes->isVisible());
        QCOMPARE(disk->property("displayText").toString(), QString("自动"));
        QCOMPARE(writes->property("displayText").toString(), QString("不限"));
        click(disk);
        QTRY_VERIFY(findVisual(w->contentItem(), "maxCacheDiskEntry4"));
        click(findVisual(w->contentItem(), "maxCacheDiskEntry4"));
        QTRY_COMPARE(w->property("draft").toMap()["maxCacheDisk"].toString(), QString("64G"));
        click(writes);
        QTRY_VERIFY(findVisual(w->contentItem(), "maxCacheDiskWritesEntry5"));
        click(findVisual(w->contentItem(), "maxCacheDiskWritesEntry5"));
        QTRY_VERIFY(findVisual(w->contentItem(), "maxCacheDiskWritesInput"));
        auto *field = findVisual(w->contentItem(), "maxCacheDiskWritesInput");
        field->setProperty("text", "75");
        QTest::keyClick(w, Qt::Key_Return);
        QTRY_COMPARE(w->property("draft").toMap()["maxCacheDiskWrites"].toString(), QString("75G"));
        const auto draft = w->property("draft").toMap();
        QVERIFY(validProfile(draft));
        QVERIFY(QDir().mkpath(path("config/profiles")));
        QVERIFY(view.studio.save(draft));
        QCOMPARE(profile(model)["maxCacheDiskWrites"].toString(), QString("75G"));
        QCOMPARE(profile(model)["maxCacheDisk"].toString(), QString("64G"));
        auto legacy = draft;
        legacy.remove("maxCacheDisk");
        legacy.remove("maxCacheDiskWrites");
        QVERIFY(write("config/profiles/sample.json", legacy));
        QCOMPARE(profile(model)["maxCacheDiskWrites"].toString(), QString("0"));
        QCOMPARE(profile(model)["maxCacheDisk"].toString(), QString("auto"));
        QVERIFY(QFile::remove(path("config/profiles/sample.json")));
    }

    void splashQuickCache() {
        TestWindow view;
        auto *root = view.window();
        QVERIFY(root);
        auto field = [&] { return findVisual(root->contentItem(), "quick_sparseKvMemory"); };
        view.studio.setProperty("current", Map{});
        QTRY_VERIFY(field() && field()->isVisible() && !field()->isEnabled());
        auto config = view.studio.property("profile").toMap();
        config["sparseKvMemory"] = "768M";
        view.studio.setProperty("profile", config);
        view.studio.setProperty("current", Map{{"id", "test"}, {"family", "Qwen4-35B-A3B"}});
        QTRY_VERIFY(field() && field()->isVisible() && field()->isEnabled());
        QTRY_COMPARE(field()->property("value").toString(), QString("768M"));
        view.studio.setProperty("current", Map{{"id", "other"}, {"family", "Flint"}});
        QTRY_VERIFY(field() && field()->isVisible() && !field()->isEnabled());
    }
    void documentWorkbench() {
        const auto shots=qEnvironmentVariable("LLM_STUDIO_TEST_SHOTS");
        TestWindow view;
        auto *root=view.window();
        QVERIFY(root);
        auto *d=qobject_cast<Documents *>(view.studio.documents());
        QVERIFY(d);
        root->setProperty("page",9);
        QTRY_VERIFY(root->findChild<QObject *>("workbench"));
        auto *bench=root->findChild<QObject *>("workbench");
        d->prefer(bench->property("modeKey").toString(),true);
        QTRY_VERIFY(bench->property("scanning").toBool());
        QTemporaryDir tmp;
        const auto pdf=tmp.filePath("Project Brief.pdf");
        {
            QPdfWriter writer(pdf);
            writer.setResolution(100);
            QPainter p(&writer);
            for(int i=0;i<2;++i) {
                if(i) QVERIFY(writer.newPage());
                p.setPen(QColor("#1671ca"));
                p.fillRect(54,70,60,7,QColor("#1671ca"));
                p.setFont(QFont("Helvetica",14,QFont::Bold));
                p.drawText(54,114,"FIELD NOTES     /     0"+QString::number(i+1));
                p.setPen(QColor("#142840"));
                p.setFont(QFont("Helvetica",32,QFont::Bold));
                p.drawText(54,202,"Project Aurora");
                p.setFont(QFont("Helvetica",16));
                p.drawText(54,270,"Quarterly review   /   2026");
                p.drawText(54,325,"Team progress and delivery milestones");
                p.fillRect(54,390,646,64,QColor("#e5f2ff"));
                QStringList lines{"Region|Orders|Growth","North|7124|18%","South|3280|12%","West|1820|9%"};
                for(int r=0;r<lines.size();++r) {
                    auto fields=lines[r].split('|');
                    for(int j=0;j<3;++j) p.drawText(76+220*j,432+72*r,fields[j]);
                    p.setPen(QColor("#d2deea"));
                    p.drawLine(54,457+72*r,700,457+72*r);
                    p.setPen(QColor("#142840"));
                }
                p.drawText(54,780,"Next review: October 2026");
            }
        }
        d->add({QUrl::fromLocalFile(pdf)});
        QCOMPARE(d->pages().size(),2);
        d->prefer("layer",true);
        d->start("all","1-2");
        QTRY_VERIFY(!d->busy());
        QVERIFY(d->text().contains("Aurora"));
        d->edit("# Project Aurora\n\nQuarterly review / 2026\n\nTeam progress and delivery milestones\n\n| Region | Orders | Growth |\n| --- | --- | --- |\n| North | 7124 | 18% |\n| South | 3280 | 12% |\n| West | 1820 | 9% |\n\nNext review: October 2026");
        QVERIFY(d->dirty());
        QVERIFY(d->html().contains("<table"));
        const auto content = d->text();
        const QString code = "#include <iostream>\nint main() {\n    std::cout << \"$foo_bar$\";\n}";
        const auto raw = "<md>><code><loc_0><loc_0><loc_500><loc_500><_C++_>" + code + "</md>";
        d->edit(raw);
        QCOMPARE(d->text(), raw);
        const auto preview = d->html();
        QVERIFY(!preview.contains("loc_0"));
        QVERIFY(preview.contains("<pre"));
        QTextDocument decoded;
        decoded.setHtml(preview);
        QCOMPARE(decoded.toPlainText().trimmed(), code);
        if (!shots.isEmpty()) {
            QTest::qWait(200);
            QVERIFY(root->grabWindow().save(shots+"/code.png"));
        }
        const auto markdown = tmp.filePath("code.md");
        d->save(QUrl::fromLocalFile(markdown), "md", false, false, false);
        QFile source(markdown);
        QVERIFY(source.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(source.readAll()).startsWith("```cpp\n" + code + "\n```\n"));
        d->edit(content);
        auto *editor = findVisual(root->contentItem(), "ocrSource");
        QVERIFY(editor);
        for (QString mode : {"light", "dark"}) {
            view.studio.setViewOption("appearance", mode);
            for (int tab : {0, 1, 2}) {
                bench->setProperty("resultMode",tab);
                QCOMPARE(editor->property("color").value<QColor>(), QColor(mode == "dark" ? "#edf3fc" : "#192333"));
                QCOMPARE(d->text(), content);
                if (!shots.isEmpty()) {
                    QTest::qWait(120);
                    QVERIFY(root->grabWindow().save(shots + "/ocr-" + mode + QString::number(tab) + ".png"));
                }
            }
        }
        bench->setProperty("resultMode",0);
        view.studio.setViewOption("appearance", "system");
        if(!shots.isEmpty()) {
            QTest::qWait(350);
            QVERIFY(root->grabWindow().save(shots+"/workbench.png"));
        }
        root->setProperty("page",0);
        QTest::qWait(50);
        QCOMPARE(d->pages().size(),2);
        QSignalSpy conflicts(d,&Documents::conflict);
        for(QString ext:{"md","txt","html","docx","xlsx","pdf"}) {
            auto file=tmp.filePath("out."+ext);
            auto dest=QUrl::fromLocalFile(file);
            d->save(dest,ext,false,false,false);
            QVERIFY(QFileInfo(file).size()>10);
            if(ext=="pdf") {
                QPdfDocument doc;
                QCOMPARE(doc.load(file),QPdfDocument::Error::None);
                QCOMPARE(doc.pageCount(),2);
                QVERIFY(doc.getAllText(0).text().contains("Aurora"));
            }
            if(ext=="docx" || ext=="xlsx")
                QCOMPARE(QProcess::execute("/usr/bin/unzip",{"-tq",file}),0);
            d->save(dest,ext,false,false,false);
        }
        QCOMPARE(conflicts.count(),6);
        d->save(QUrl::fromLocalFile(tmp.path()),"md",true,true,false);
        QVERIFY(QFileInfo::exists(tmp.filePath("Project Brief-OCR-002.md")));
        QVERIFY(!d->dirty());
        d->transform("crop",QRectF(.1,.2,.5,.7));
        d->transform("rotate");
        d->transform("straighten");
        d->transform("reset");
        d->remove(true);
        QCOMPARE(d->index(),-1);
    }
    void documentQueue() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        class Probe : public ChatSession {
        public:
            Probe(quint16 port) {
                network.setProxy(QNetworkProxy::NoProxy);
                chatRequest.setUrl(QUrl(QString("http://127.0.0.1:%1/v1/chat/completions").arg(port)));
                ready=images=true;
                chatModel="demo";
            }
        } chat(server.serverPort());
        Documents d(&chat);
        QTemporaryDir tmp;
        QImage im(30,40,QImage::Format_RGB32);
        im.fill(Qt::green);
        for (auto ext : {"jpg","png","bmp","tiff","webp"}) QVERIFY(im.save(tmp.filePath(QString("scan.")+ext)));
        d.add({QUrl::fromLocalFile(tmp.path())});
        QCOMPARE(d.pages().size(),5);
        auto respond=[](QTcpSocket *peer,QByteArray body) {
            peer->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "+QByteArray::number(body.size())+"\r\n\r\n"+body);
            peer->disconnectFromHost();
        };
        const QByteArray result=R"({"choices":[{"message":{"content":"```markdown\n# Title\n```"}}]})";
        d.start("all","");
        QTRY_VERIFY(server.hasPendingConnections());
        auto *first=server.nextPendingConnection();
        QTRY_VERIFY(first->peek(32000).contains("data:image/jpeg"));
        QVERIFY(chat.send("priority",{}));
        QVERIFY(chat.generating());
        d.pause();
        respond(first,result);
        QTRY_VERIFY(server.hasPendingConnections());
        auto *text=server.nextPendingConnection();
        QTRY_VERIFY(text->peek(32000).contains("priority"));
        QVERIFY(!text->peek(32000).contains("data:image"));
        respond(text,"data: {\"choices\":[{\"delta\":{\"content\":\"answer\"}}]}\n\ndata: [DONE]\n\n");
        QTRY_VERIFY(!chat.generating());
        QCOMPARE(d.text(),QString("# Title"));
        QVERIFY(d.property("paused").toBool());
        d.pause();
        QTRY_VERIFY(server.hasPendingConnections());
        auto *second=server.nextPendingConnection();
        QTRY_VERIFY(second->peek(32000).contains("data:image/jpeg"));
        respond(second,"{}");
        QTRY_COMPARE(d.pages().at(1).toMap()["status"].toString(),QString("失败"));
        d.cancel();
        d.start("failed","");
        QTRY_VERIFY(server.hasPendingConnections());
        auto *retry=server.nextPendingConnection();
        QTRY_VERIFY(retry->peek(32000).contains("data:image/jpeg"));
        respond(retry,result);
        QTRY_VERIFY(!d.busy());
        d.select(1);
        QCOMPARE(d.text(),QString("# Title"));
        d.start("one","");
        d.cancel();
        QVERIFY(!d.busy());
        QVERIFY(chat.property("archives").toList().isEmpty());
    }
    void documentLive() {
        if(!qEnvironmentVariableIsSet("STUDIO_LOCAL_OCR_TEST_PORT")) QSKIP("Optional localhost OCR probe");
        class Probe:public ChatSession {
        public:
            Probe() {
                chatRequest.setUrl(QUrl(QString("http://127.0.0.1:%1/v1/chat/completions").arg(qEnvironmentVariableIntValue("STUDIO_LOCAL_OCR_TEST_PORT"))));
                network.setProxy(QNetworkProxy::NoProxy);
                ready=images=true;
                chatModel="studio-test";
            }
        } chat;
        Documents d(&chat);
        d.prefer("layer",false);
        QTemporaryDir tmp;
        for(QString code:{"7124","3058"}) {
            auto path=tmp.filePath(code+".png");
            QImage image(1050,480,QImage::Format_RGB32);
            image.fill(Qt::white);
            QPainter p(&image);
            p.setFont(QFont("Helvetica",55,QFont::Bold));
            p.drawText(65,170,"Project Aurora");
            p.setFont(QFont("Helvetica",48));
            p.drawText(65,310,"Invoice "+code);
            p.end();
            QVERIFY(image.save(path));
            d.add({QUrl::fromLocalFile(path)});
        }
        d.start("all","");
        QTRY_VERIFY_WITH_TIMEOUT(!d.busy(),120000);
        for(int i=0;i<2;++i) {
            d.select(i);
            qInfo()<<d.text().left(200)<<d.property("status");
            QVERIFY(d.text().contains(i?"3058":"7124"));
            QVERIFY(!d.text().contains(i?"7124":"3058"));
        }
        QVERIFY(chat.property("archives").toList().isEmpty());
    }
    void markdownChat() {
        TestWindow view;
        auto *root = view.window();
        QVERIFY(root);
        root->setProperty("page",9);
        QTRY_VERIFY(root->findChild<QObject *>("chatOutput"));
        auto *output = root->findChild<QObject *>("chatOutput");
        auto *toggle = root->findChild<QObject *>("toggleMarkdown");
        auto *session = view.studio.chat();
        const QString raw = "# Title\n\n**Strong**\n\n| A | B |\n|---|---|\n| 1 | 2 |\n\n"
                            "```cpp\nint x = 1;\n```\n\n![test](https://example.invalid/image.png)";
        QVERIFY(session->setProperty("question",QString("**literal**")));
        QVERIFY(session->setProperty("answer",raw));
        auto *quick = output->property("textDocument").value<QQuickTextDocument *>();
        QVERIFY(quick && toggle);
        auto *doc = quick->textDocument();
        QVERIFY(doc->toPlainText().contains("**literal**"));
        QVERIFY(doc->toPlainText().contains("Strong"));
        QVERIFY(!doc->toPlainText().contains("**Strong**"));
        QVERIFY(doc->toPlainText().contains("int x = 1;"));
        QVERIFY(doc->toHtml().contains("<table"));
        QVERIFY(!doc->toHtml().contains("<img"));
        QVERIFY(QMetaObject::invokeMethod(toggle,"clicked"));
        QVERIFY(doc->toPlainText().contains(raw));
        QVERIFY(QMetaObject::invokeMethod(toggle,"clicked"));
        QVERIFY(doc->toHtml().contains("<table"));
    }
    void chatEnter() {
        TestWindow view;
        auto *root = view.window();
        QVERIFY(root);
        root->setProperty("page",9);
        QTRY_VERIFY(root->findChild<QQuickItem *>("chatPrompt"));
        auto *prompt = root->findChild<QQuickItem *>("chatPrompt");
        auto *session = view.studio.chat();
        prompt->forceActiveFocus();
        prompt->setProperty("text","first");
        prompt->setProperty("cursorPosition",5);
        QTest::keyClick(root,Qt::Key_Return,Qt::ShiftModifier);
        QCOMPARE(prompt->property("text").toString(),QString("first\n"));
        session->setProperty("ready",false);
        QTest::keyClick(root,Qt::Key_Return);
        QCOMPARE(prompt->property("text").toString(),QString("first\n"));
        session->setProperty("ready",true);
        QInputMethodEvent preedit("ni",{});
        QCoreApplication::sendEvent(prompt,&preedit);
        QVERIFY(prompt->property("inputMethodComposing").toBool());
        QTest::keyClick(root,Qt::Key_Return);
        QVERIFY(!session->property("generating").toBool());
        QInputMethodEvent commit;
        commit.setCommitString("你");
        QCoreApplication::sendEvent(prompt,&commit);
        for (const auto key : {Qt::Key_Return, Qt::Key_Enter}) {
            prompt->setProperty("text","hello");
            session->setProperty("ready",true);
            QTest::keyClick(root,key);
            QVERIFY(session->property("generating").toBool());
            QVERIFY(prompt->property("text").toString().isEmpty());
            QVERIFY(QMetaObject::invokeMethod(session,"cancel"));
        }
    }
    void pasteImageReference() {
        if (QGuiApplication::platformName() != "offscreen") QSKIP("Use only the isolated clipboard");
        QString path;
        {
            TestWindow view;
            auto *w = view.window();
            QVERIFY(w && QTest::qWaitForWindowExposed(w));
            w->setProperty("painting",true);
            w->setProperty("page",9);
            QTRY_VERIFY(w->findChild<QQuickItem *>("imageReference"));
            auto *field = w->findChild<QQuickItem *>("imageReference");
            auto *prompt = w->findChild<QQuickItem *>("imagePrompt");
            auto *preview = w->findChild<QQuickItem *>("referencePreview");
            QVERIFY(field && prompt && preview);
            auto *clip = QGuiApplication::clipboard();
            prompt->forceActiveFocus();
            clip->setText("still life");
            QTest::keyClick(w,Qt::Key_V,Qt::ControlModifier);
            QTRY_COMPARE(prompt->property("text").toString(),"still life");
            QImage image(18,12,QImage::Format_RGB32);
            image.fill(Qt::blue);
            image.setText("Description","metadata");
            clip->setImage(image);
            for (auto *item : {prompt,field}) {
                item->forceActiveFocus();
                QTest::keyClick(w,Qt::Key_V,Qt::ControlModifier);
                const auto file = field->property("text").toString();
                QVERIFY(!file.isEmpty() && file != path);
                path = file;
                QTRY_COMPARE(preview->property("status").toInt(),1);
                QCOMPARE(QImage(path).size(),image.size());
                QVERIFY(QImage(path).text("Description").isEmpty());
                QCOMPARE(prompt->property("text").toString(),"still life");
            }
            clip->clear();
            QTRY_VERIFY(preview->isVisible() && preview->height() > 120);
            auto *zoom = w->findChild<QObject *>("imageZoom");
            auto *enlarge = w->findChild<QQuickItem *>("enlargeReference");
            QVERIFY(zoom && enlarge && enlarge->isEnabled());
            QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier,
                              enlarge->mapToScene(enlarge->boundingRect().center()).toPoint());
            QTRY_VERIFY(zoom->property("visible").toBool());
            QCOMPARE(zoom->property("preview").toUrl().toLocalFile(),path);
            QVERIFY(QMetaObject::invokeMethod(zoom,"close"));
            QVERIFY(QMetaObject::invokeMethod(w->findChild<QQuickItem *>("clearReference"),"clicked"));
            QTRY_VERIFY(!preview->isVisible());
            QVERIFY(field->property("text").toString().isEmpty());
            if (view.studio.images.supportsPhotos()) {
                auto *button = w->findChild<QQuickItem *>("chooseReference");
                QVERIFY(button && QMetaObject::invokeMethod(button,"clicked"));
                QTRY_VERIFY(w->findChild<QObject *>("referenceSources")->property("visible").toBool());
            }
        }
        QVERIFY(!QFile::exists(path));
    }
    void pasteIntoChat() {
        if (QGuiApplication::platformName() != "offscreen") QSKIP("Use only the isolated clipboard");
        TestWindow view;
        auto *root = view.window();
        QVERIFY(root);
        root->setProperty("page",9);
        QTRY_VERIFY(root->findChild<QQuickItem *>("chatPrompt"));
        auto *prompt = root->findChild<QQuickItem *>("chatPrompt");
        auto *chat = root->findChild<QObject *>("localChat");
        auto *clip = QGuiApplication::clipboard();
        prompt->forceActiveFocus();
        clip->setText("test");
        QTest::keyClick(root,Qt::Key_V,Qt::ControlModifier);
        QTRY_COMPARE(prompt->property("text").toString(),QString("test"));
        QImage img(12,12,QImage::Format_RGB32);
        img.fill(Qt::blue);
        clip->setImage(img);
        QVERIFY(clip->mimeData()->hasImage());
        QVERIFY(view.studio.chat()->setProperty("images",true));
        QTest::keyClick(root,Qt::Key_V,Qt::ControlModifier);
        QCOMPARE(chat->property("attachment").toUrl().scheme(),QString("clipboard"));
        QCOMPARE(prompt->property("text").toString(),QString("test"));
        QTRY_COMPARE(root->findChild<QObject *>("chatThumbnail")->property("status").toInt(),1);
        QVERIFY(QMetaObject::invokeMethod(chat,"removeImage"));
        QVERIFY(chat->property("attachment").toUrl().isEmpty());
        clip->clear();
    }
    void imageReleaseVerification() {
        const QString tag="1.2.3";
        const QByteArray hash(64,'a');
        auto link=QByteArray("<li class=\"file\"><a href=\"/astral-sh/uv/releases/download/1.2.3/uv-aarch64-apple-darwin.tar.gz\">uv</a>");
        auto row=link+"<span>sha256:"+hash+"</span></li>";
        QCOMPARE(ImageRelease::pageAsset("mlx",tag,row)["sha256"].toByteArray(),hash);
        QVERIFY(ImageRelease::pageAsset("mlx",tag,row+row).isEmpty());
        QVERIFY(ImageRelease::pageAsset("mlx",tag,link+"</li><li class=\"other\"><span>sha256:"+hash+"</span></li>").isEmpty());
        QVERIFY(ImageRelease::pageAsset("mlx","1.2.4",row).isEmpty());
        QVERIFY(ImageRelease::pageAsset("mlx",tag,row.replace("apple-darwin","unknown-linux")).isEmpty());
    }
    void pictureOnlineMetadata() {
        if (!qEnvironmentVariableIsSet("STUDIO_CHECK_IMAGE_METADATA"))
            return;
        TestWindow view;
        auto &pic = view.studio.images;
        static_cast<Discovery *>(pic.feed())->versions.endpoint = Registry::modelEndpoint + "api/models/";
        pic.search("Z-Image-Turbo", "image");
        for (auto key : {"sd", "mlx"})
            pic.checkTool(key);
        for (auto key : {"sd", "mlx"}) {
            auto release = [&] { return pic.property("releases").toMap().value(key).toMap(); };
            QTRY_VERIFY_WITH_TIMEOUT(!release()["checking"].toBool(), 95000);
            QVERIFY2(release()["size"].toLongLong() > 0, qPrintable(release()["error"].toString()));
            qInfo() << key << release()["version"] << release()["source"];
        }
        QTRY_VERIFY_WITH_TIMEOUT(!pic.property("searching").toBool(), 30000);
        const auto results = pic.property("results").toList();
        QVERIFY2(!results.isEmpty(), qPrintable(pic.property("queryStatus").toString()));
        const auto repo = results.first().toMap()["repo"].toString();
        const auto author = repo.section('/', 0, 0);
        pic.checkCards(author);
        pic.stopCards();
        QVERIFY(!pic.checkingCards());
        pic.checkCards(author);
        QTRY_VERIFY_WITH_TIMEOUT(!pic.checkingCards(), 45000);
        auto first = pic.property("results").toList().first().toMap();
        QVERIFY(first["checked"].toBool() || !first["marker"].toString().isEmpty());
        pic.inspect(repo);
        QTRY_VERIFY_WITH_TIMEOUT(!pic.property("searching").toBool(), 30000);
        QVERIFY2(!pic.property("candidates").toList().isEmpty(), qPrintable(pic.property("queryStatus").toString()));
    }
    void versionPrefetch() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        TestWindow view;
        const auto url = QString("http://127.0.0.1:%1/api/models").arg(server.serverPort());
        const QString repo = "Other/Example-GGUF";
        QString sha(40, 'a');
        int manifests = 0;
        auto send = [](QTcpSocket *socket, QJsonDocument data) {
            auto body = data.toJson(QJsonDocument::Compact);
            socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                          QByteArray::number(body.size()) + "\r\n\r\n" + body);
            socket->disconnectFromHost();
        };
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            while (server.hasPendingConnections()) {
                auto *socket = server.nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                    if (!socket->canReadLine() || socket->property("handled").toBool()) return;
                    socket->setProperty("handled", true);
                    const auto request = socket->readLine();
                    socket->readAll();
                    QJsonObject meta{{"id",repo},{"sha",sha}};
                    if (request.startsWith("GET /api/models?")) {
                        send(socket, QJsonDocument(QJsonArray{meta}));
                        return;
                    }
                    QVERIFY(request.startsWith("GET /api/models/Other/Example-GGUF?blobs=true "));
                    ++manifests;
                    QJsonArray files;
                    for (const auto &file : {"other-Q4_K_M-00001-of-00002.gguf",
                                             "other-Q4_K_M-00002-of-00002.gguf", "mmproj-BF16.gguf"})
                        files.append(QJsonObject{{"rfilename",file},{"size",12345},
                                     {"lfs",QJsonObject{{"sha256",QString(64,'b')}}}});
                    meta["siblings"] = files;
                    send(socket, QJsonDocument(meta));
                });
            }
        });
        auto &lib = view.library;
        auto &pic = view.studio.images;
        auto *images = static_cast<Discovery *>(pic.feed());
        for (auto *feed : {&lib.discovery, images}) {
            feed->endpoint = url;
            feed->versions.endpoint = url + "/";
            feed->network.setProxy(QNetworkProxy::NoProxy);
            feed->versions.network.setProxy(QNetworkProxy::NoProxy);
            feed->picks.clear();
        }
        QSignalSpy opened(&lib, &Library::showVariants);
        lib.discovery.ensure();
        QTRY_VERIFY(lib.discovery.versions.contains(repo));
        QCOMPARE(opened.count(), 0);
        QCOMPARE(manifests, 1);
        lib.inspect(repo);
        QCOMPARE(opened.count(), 1);
        QCOMPARE(lib.options.size(), 1);
        const auto entry = lib.options.first().toMap();
        QCOMPARE(entry["quant"].toString(), "Q4_K_M");
        QCOMPARE(entry["bytes"].toLongLong(), 24690);
        QCOMPARE(entry["projectors"].toList().size(), 1);
        lib.items << entry;
        lib.inspect(repo);
        QCOMPARE(opened.count(), 2);
        QVERIFY(!lib.options.first().toMap()["installed"].toBool());
        const auto folder = settings().value("models").toString();
        for (const auto &v : entry.value("files").toList()) {
            const auto part = v.toMap();
            if (part.value("role") != "weight") continue;
            QFile file(folder + "/" + part.value("path").toString());
            QVERIFY(QDir().mkpath(QFileInfo(file).absolutePath()));
            QVERIFY(file.open(QIODevice::NewOnly | QIODevice::WriteOnly));
            QVERIFY(file.resize(part.value("size").toLongLong()));
        }
        lib.inspect(repo);
        QCOMPARE(opened.count(), 3);
        QVERIFY(lib.options.first().toMap()["installed"].toBool());
        lib.discovery.selectOrder(true);
        QTRY_VERIFY(!lib.discovery.loading());
        QVERIFY(!lib.discovery.versions.running.contains(repo));
        QCOMPARE(manifests, 1);
        sha.fill('c');
        lib.discovery.refresh();
        QTRY_VERIFY(lib.discovery.versions.contains(repo) &&
                    lib.discovery.versions.cache.object(repo)->revision == sha);
        QCOMPARE(manifests, 2);
        QVERIFY(!lib.waiting && !lib.transfer.busy());

        QSignalSpy inspected(&pic, &Pictures::inspected);
        images->ensure();
        QTRY_VERIFY(images->versions.contains(repo));
        QCOMPARE(inspected.size(), 0);
        pic.inspect(repo);
        QCOMPARE(inspected.size(), 1);
        QCOMPARE(pic.property("candidates").toList().size(), 3);
        QCOMPARE(manifests, 3);
        pic.inspect(repo, true);
        QTRY_COMPARE(inspected.size(), 2);
        QCOMPARE(manifests, 4);
        QVERIFY(pic.downloads().isEmpty());

        // A click while the prefetch is pending must share the same request.
        lib.discovery.versions.cache.clear();
        lib.discovery.versions.warm(repo);
        lib.inspect(repo);
        QVERIFY(lib.waiting);
        QTRY_COMPARE(opened.size(), 4);
        QCOMPARE(manifests, 5);
        QVERIFY(!lib.waiting);
    }
    void discoveryScrolling() {
        for (bool images : {false, true}) {
            TestWindow view;
            auto *w = view.window();
            QVERIFY(w);
            w->resize(1060, 710);
            auto *catalog = images ? static_cast<QObject *>(&view.studio.images) : &view.library;
            auto *feed = static_cast<Discovery *>(catalog->property("feed").value<QObject *>());
            List models;
            for (int i = 0; i < 240; ++i)
                models << Map{{"repo",QString("demo/model%1-GGUF").arg(i)},{"kind","GGUF"},{"downloads",i},
                              {"marker",i % 2 ? "uncensored" : ""},{"checked",true}};
            catalog->setProperty("results", models.mid(0, 2));
            feed->rankings[0].cursor = "more";
            w->setProperty("imageMode", images);
            w->setProperty("page", 4);
            const auto name = images ? "imageResults" : "discoveryResults";
            QTRY_VERIFY(w->findChild<QQuickItem *>(name));
            auto *grid = w->findChild<QQuickItem *>(name);
            QTRY_COMPARE(grid->property("count").toInt(), 2);
            w->setProperty(images ? "imagePolicy" : "languagePolicy", 1);
            QTRY_COMPARE(grid->property("count").toInt(), 1);
            QTest::qWait(50);
            QVERIFY(!feed->loading() && feed->error().isEmpty());
            auto *more = findVisual(w->contentItem(), "loadMoreModels");
            QVERIFY(more && more->isVisible());
            QSignalSpy clicks(more, SIGNAL(clicked()));
            QTest::mouseClick(w, Qt::LeftButton, {}, more->mapToScene(more->boundingRect().center()).toPoint());
            QCOMPARE(clicks.size(), 1);
            QCOMPARE(feed->rankings[0].target, 2 * qCeil(grid->height() / grid->property("cellHeight").toReal()));
            // The offline endpoint can finish before mouseClick returns.
            QTRY_VERIFY(!feed->loading());
            QVERIFY(feed->more() && !feed->error().isEmpty());
            catalog->setProperty("results", models);
            QTRY_COMPARE(grid->property("count").toInt(), 120);
            QTest::qWait(50);
            grid->setProperty("contentY", 500.);
            QSignalSpy reset(feed, &QAbstractItemModel::modelReset);
            QSignalSpy added(feed, &QAbstractItemModel::rowsInserted);
            QVERIFY(QMetaObject::invokeMethod(grid, "flick", Q_ARG(double, 0.), Q_ARG(double, -1800.)));
            QVERIFY(grid->property("flicking").toBool());
            // A late match would move an existing card. Only the tail can be
            // added while the flick is active, even across multiple notifications.
            models[40] = Map{{"repo","demo/model40-GGUF"},{"kind","GGUF"},{"marker","uncensored"},{"downloads",40}};
            catalog->setProperty("results", models);
            feed->syncResults();
            QCOMPARE(grid->property("count").toInt(), 120);
            QCOMPARE(added.size(), 0);
            for (int i = 240; i < 264; ++i)
                feed->rows << Map{{"repo",QString("demo/model%1-GGUF").arg(i)},{"kind","GGUF"},{"downloads",i},{"marker","uncensored"}};
            feed->publish(false);
            QCOMPARE(grid->property("count").toInt(), 144);
            QCOMPARE(added.size(), 1);
            QVERIFY(grid->property("flicking").toBool());
            QTRY_VERIFY(grid->property("contentY").toReal() > 500);
            QTRY_COMPARE(grid->property("count").toInt(), 145);
            QCOMPARE(added.size(), 2);
            QCOMPARE(reset.size(), 0);
            QCOMPARE(grid->property("boundsBehavior").toInt(), 0); // Flickable.StopAtBounds

            // A short forward flick well before the final row should now
            // prefetch. The offline reply leaves the cached list intact.
            feed->rankings[0].error.clear();
            emit feed->changed();
            const auto end = grid->property("originY").toReal() + grid->property("contentHeight").toReal() - grid->height();
            grid->setProperty("contentY", end - 1.6 * grid->height());
            QVERIFY(QMetaObject::invokeMethod(grid, "flick", Q_ARG(double, 0.), Q_ARG(double, -550.)));
            QTRY_VERIFY(!feed->error().isEmpty());
            QVERIFY(grid->property("contentY").toReal() < end - grid->property("cellHeight").toReal());
            QCOMPARE(grid->property("count").toInt(), 145);
        }
    }
    void pictureRecommendations() {
        for (bool images : {true, false}) {
            TestWindow view;
            auto *w = view.window();
            QVERIFY(w);
            w->resize(1060, 710);
            QObject *catalog = images ? static_cast<QObject *>(&view.studio.images) : &view.library;
            auto *feed = static_cast<Discovery *>(catalog->property("feed").value<QObject *>());
            QVERIFY(feed && !feed->loading());
            const auto initial = feed->picks;
            QVERIFY(initial.size() >= 4);
            QSet<QString> repos;
            for (const auto &v : initial) {
                auto item = v.toMap();
                const auto repo = item["repo"].toString();
                QVERIFY(safeRepo(repo) && !repos.contains(repo));
                repos.insert(repo);
                for (const auto &key : {"title", "use", "kind"})
                    QVERIFY(!item.value(key).toString().isEmpty());
                QVERIFY(QFile::exists(":/resources/icons/art-" + item["icon"].toString() + ".svg"));
            }
            w->setProperty("imageMode", images);
            w->setProperty("page", 4);
            const QString name = images ? "imageResults" : "discoveryResults";
            QTRY_VERIFY(w->findChild<QObject *>(name));
            auto *grid = w->findChild<QObject *>(name);
            QTRY_VERIFY(!feed->loading() && !feed->error().isEmpty());
            QCOMPARE(grid->property("count").toInt(), 0);
            QVERIFY(view.studio.images.downloads().isEmpty());
            auto *retry = findVisual(w->contentItem(), "loadMoreModels");
            QVERIFY(retry && retry->isVisible());
            QCOMPARE(retry->property("text").toString(), QString("重试"));
            QVERIFY(QMetaObject::invokeMethod(retry, "clicked"));
            QTRY_VERIFY(!feed->loading());
            QVERIFY(!grid->property("pagingStarted").toBool());
            if (images && qEnvironmentVariableIsSet("STUDIO_CATALOG_SHOTS")) {
                QTest::qWait(120);
                QVERIFY(w->grabWindow().scaledToWidth(1000, Qt::SmoothTransformation)
                            .save(qEnvironmentVariable("STUDIO_CATALOG_SHOTS") + "/offline.png"));
            }
            auto *expand = findVisual(w->contentItem(), "expandPicks");
            QVERIFY(expand && expand->isVisible());
            QVERIFY(QMetaObject::invokeMethod(expand, "clicked"));
            QVERIFY(grid->property("expanded").toBool());
            QTRY_VERIFY(findVisual(w->contentItem(), "pick-" + initial.last().toMap()["repo"].toString()));
            QVERIFY(QMetaObject::invokeMethod(expand, "clicked"));
            List popular;
            for (int i = 0; i < 12; ++i)
                popular << Map{{"repo",QString("Example/Community-%1-GGUF").arg(i)}, {"kind","GGUF"},
                               {"downloads",12345}, {"checked",true}};
            catalog->setProperty("results",popular);
            feed->rankings[0].ready = true;
            feed->rankings[0].error.clear();
            feed->rankings[0].cursor = "more";
            emit feed->changed();
            emit feed->loaded();
            QCOMPARE(grid->property("count").toInt(), 12);
            const auto folder = qEnvironmentVariable("STUDIO_CATALOG_SHOTS");
            if (!folder.isEmpty()) {
                for (const auto &mode : {"light", "dark"}) {
                    view.studio.setViewOption("appearance", mode);
                    QTest::qWait(200);
                    QVERIFY(w->grabWindow().scaledToWidth(1000, Qt::SmoothTransformation)
                                .save(folder + (images ? "/recommended-" : "/language-") + mode + ".png"));
                }
                view.studio.setViewOption("appearance", "system");
            }
            grid->setProperty("contentY", 340);
            popular << Map{{"repo","Someone/New-Model"},{"kind","GGUF"},{"downloads",12}};
            catalog->setProperty("results",popular);
            emit feed->loaded();
            QCOMPARE(grid->property("count").toInt(), 13);
            QCOMPARE(grid->property("contentY").toInt(),340);
            QVERIFY(QMetaObject::invokeMethod(grid, "positionViewAtEnd"));
            QVERIFY(QMetaObject::invokeMethod(grid, "movementEnded"));
            QVERIFY(feed->loading());
            QTRY_VERIFY(!feed->loading());
            QVERIFY(!feed->error().isEmpty());
            QCOMPARE(grid->property("count").toInt(), 13);
            auto *sort = findVisual(w->contentItem(), "feedSort");
            QVERIFY(sort);
            grid->setProperty("contentY", 340);
            QTest::qWait(60);
            const auto offset = grid->property("contentY").toReal() - grid->property("originY").toReal();
            if (!folder.isEmpty())
                QVERIFY(w->grabWindow().scaledToWidth(1000, Qt::SmoothTransformation).save(folder + "/scrolled.png"));
            const auto clickSort = [&](bool latest) {
                auto pos = sort->mapToScene(QPointF(sort->width() * (latest ? .75 : .25), sort->height()/2));
                QTest::mouseClick(w, Qt::LeftButton, {}, pos.toPoint());
            };
            clickSort(true);
            QTRY_VERIFY(feed->latest && !feed->loading());
            QCOMPARE(grid->property("count").toInt(), 0);
            clickSort(false);
            QTRY_VERIFY(!feed->latest);
            QVERIFY(!feed->loading());
            QTest::qWait(80);
            QCOMPARE(grid->property("count").toInt(), 13);
            QCOMPARE(grid->property("contentY").toReal() - grid->property("originY").toReal(), offset);
            auto *refresh = findVisual(w->contentItem(), "refreshRanking");
            QVERIFY(refresh && QMetaObject::invokeMethod(refresh, "clicked"));
            QVERIFY(feed->refreshing());
            QTRY_VERIFY(!feed->loading());
            QVERIFY(feed->error().contains("保留"));
            QCOMPARE(grid->property("count").toInt(), 13);
            feed->leave();
            catalog->setProperty("results", List{});
            auto *back = w->findChild<QObject *>(images ? "returnToImageRecommendations" : "returnToLanguageRecommendations");
            QVERIFY(back && back->property("visible").toBool());
            QVERIFY(QMetaObject::invokeMethod(back, "clicked"));
            QTRY_VERIFY(feed->active && !feed->latest && !feed->loading());
            QCOMPARE(feed->picks, initial);
            QVERIFY(!back->property("visible").toBool());
        }
    }
    void pictureFilters() {
        QVERIFY(ModelCards::marker("Uncensored/Art", "并非无审查", {"nsfw"}).isEmpty());
        QVERIFY(ModelCards::marker("Example/Art", "not an uncensored model", {"nsfw"}).isEmpty());
        auto tagged = ModelCards::marker("Example/Art", "", {"uncensored"});
        QVERIFY(tagged.startsWith("仓库标签"));
        TestWindow view;
        auto *w = view.window();
        QVERIFY(w);
        w->resize(1060, 710);
        auto &pic = view.studio.images;
        List results;
        for (const auto &repo : QStringList{"Alice/Art", "Bob/Art-uncensored", "Alice/Style", "Bob/Art"}) {
            results << Map{{"repo", repo}, {"kind", "LoRA"}, {"downloads", 123}, {"checked", true},
                           {"marker", repo == "Alice/Art" ? tagged : ModelCards::marker(repo, "")}};
        }
        pic.setProperty("results", results);
        w->setProperty("imageMode", true);
        w->setProperty("page", 4);
        QTRY_VERIFY(w->findChild<QObject *>("imageResults"));
        auto *grid = w->findChild<QObject *>("imageResults");
        auto *filter = w->findChild<QObject *>("imageUncensoredFilter");
        auto *author = w->findChild<QObject *>("imageAuthorFilter");
        QVERIFY(filter && author);
        QCOMPARE(grid->property("count").toInt(), 4);
        filter->setProperty("currentIndex", 1);
        QVERIFY(QMetaObject::invokeMethod(filter, "activated", Q_ARG(int, 1)));
        QCOMPARE(grid->property("count").toInt(), 2);
        QVERIFY(!pic.checkingCards());
        QTRY_VERIFY(findVisual(w->contentItem(), "uncensoredPill"));
        auto *badge = findVisual(w->contentItem(), "uncensoredPill");
        QTRY_VERIFY(badge->isVisible());
        QCOMPARE(badge->property("text").toString(), QString("标注无审查"));
        QVERIFY(!badge->property("marker").toString().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(author, "activated", Q_ARG(int, 1)));
        QCOMPARE(grid->property("count").toInt(), 1);
        results[2] = Map{{"repo","Alice/Style"}, {"kind","LoRA"}, {"downloads", 123},
                         {"marker", ModelCards::marker("Alice/Style", "无审查版本")}};
        pic.setProperty("results", results);
        QCOMPARE(grid->property("count").toInt(), 2);
        auto folder = qEnvironmentVariable("STUDIO_CATALOG_SHOTS");
        if (!folder.isEmpty()) {
            QTest::qWait(200);
            QVERIFY(w->grabWindow().scaledToWidth(900, Qt::SmoothTransformation).save(folder + "/filter.png"));
        }
        QPointer<QObject> previousGrid(grid);
        w->setProperty("page", 3);
        QTRY_VERIFY(w->findChild<QObject *>("imageLibrary"));
        QTRY_VERIFY(previousGrid.isNull());
        w->setProperty("page", 4);
        QTRY_VERIFY(w->findChild<QObject *>("imageResults"));
        grid = w->findChild<QObject *>("imageResults");
        filter = w->findChild<QObject *>("imageUncensoredFilter");
        author = w->findChild<QObject *>("imageAuthorFilter");
        QVERIFY(filter && author);
        QCOMPARE(filter->property("currentIndex").toInt(), 1);
        QCOMPARE(author->property("currentIndex").toInt(), 1);
        QCOMPARE(grid->property("count").toInt(), 2);
        filter->setProperty("currentIndex", 0);
        QVERIFY(QMetaObject::invokeMethod(filter, "activated", Q_ARG(int, 0)));
        QVERIFY(QMetaObject::invokeMethod(author, "activated", Q_ARG(int, 0)));
        QCOMPARE(grid->property("count").toInt(), 4);
    }
    void pictureCatalog() {
        TestWindow view;
        auto *w=view.window();
        QVERIFY(w);
        w->resize(1060,710);
        auto &pic=view.studio.images;
        auto capture=[w](QString label){
            auto folder=qEnvironmentVariable("STUDIO_CATALOG_SHOTS");
            if(folder.isEmpty())return;
            QTest::qWait(240);
            QVERIFY(w->grabWindow().scaledToWidth(820,Qt::SmoothTransformation).save(folder+"/"+label+".png"));
        };
        const QString repo="Example/Art-Model";
        const QString file="models/images/"+repo+"/0123456789ab/art.Q4_K_M.gguf";
        QDir().mkpath(QFileInfo(path(file)).absolutePath());
        QFile f(path(file));QVERIFY(f.open(QIODevice::WriteOnly));f.write("fixture");f.close();
        const auto cleanup=qScopeGuard([&]{f.remove();});
        w->setProperty("imageMode",true);
        w->setProperty("page",3);
        QTRY_VERIFY(w->findChild<QObject *>("imageLibrary"));
        auto *library=w->findChild<QObject *>("imageLibrary");
        QTRY_VERIFY(!library->property("current").toMap().isEmpty());
        QCOMPARE(w->property("imageInventory").toList().size(), 1);
        capture("models");
        QVERIFY(QMetaObject::invokeMethod(library,"openEditor"));
        auto *editor=w->findChild<QObject *>("imageProfileEditor");
        QVERIFY(editor);
        QTRY_VERIFY(editor->property("visible").toBool());
        auto *manual = editor->findChild<QObject *>("manualArchitecture");
        QVERIFY(manual && manual->property("visible").toBool());
        QVERIFY(!editor->property("detected").toBool());
        capture("editor");
        QMetaObject::invokeMethod(editor,"close");
        pic.setProperty("results",List{Map{{"repo",repo},{"downloads",123456},{"kind","GGUF"}},
                                       Map{{"repo","Example/Studio"},{"downloads",1234},{"kind","Safetensors"}}});
        w->setProperty("page",4);
        QTRY_VERIFY(w->findChild<QObject *>("imageResults"));
        auto *indicator=findVisual(w->contentItem(),"searchStatus");
        QVERIFY(indicator);
        pic.setProperty("queryStatus","正在搜索模型…");
        pic.setProperty("searching",true);
        QTRY_VERIFY(indicator->isVisible());
        auto *spinner = findVisual(indicator,"searchSpinner");
        QVERIFY(spinner);
        QVERIFY(!spinner->isVisible());
        w->setProperty("motion",true);
        QTRY_VERIFY(spinner->isVisible() && spinner->property("running").toBool());
        const auto angle = spinner->rotation();
        QTRY_VERIFY(spinner->rotation() != angle);
        capture("searching");
        w->setProperty("motion",false);
        pic.setProperty("searching",false);
        pic.setProperty("queryStatus","");
        QTRY_VERIFY(!indicator->isVisible());
        capture("discover");
        pic.setProperty("candidates",List{Map{{"repo",repo},{"file","art.Q4_K_M.gguf"},{"size",1024},{"url","sample"}}});
        emit pic.inspected(repo);
        QVERIFY(w->findChild<QObject *>("imageVersions"));
        QTRY_VERIFY(w->findChild<QObject *>("imageVersions")->property("visible").toBool());
        capture("versions");
        w->setProperty("page",7);
        QTRY_VERIFY(w->findChild<QObject *>("imageTools"));
        capture("tools");
        auto *installer = w->findChild<QObject *>("imageInstaller");
        QVERIFY(installer);
        pic.setProperty("releases",Map{{"sd",Map{{"version","v1.2.3"},{"size",5242880}}}});
        QVERIFY(QMetaObject::invokeMethod(installer,"show",Q_ARG(QVariant,QVariant(0))));
        QTRY_VERIFY(installer->property("visible").toBool());
        capture("installer");
        QMetaObject::invokeMethod(installer,"close");
        w->setProperty("imageMode",false);
        w->setProperty("page",4);
        QTRY_VERIFY(w->findChild<QObject *>("discoveryResults"));
        auto *lm=findVisual(w->contentItem(),"searchStatus");
        QVERIFY(lm);
        view.library.note("正在搜索模型…",true);
        QTRY_VERIFY(lm->isVisible());
        view.library.note("没有匹配的模型");
        QTRY_VERIFY(!lm->isVisible());
    }
    void picturePages() {
        TestWindow view;
        auto *root = view.window();
        QVERIFY(root);
        root->setProperty("imageMode", true);
        for (auto [page, name] : QMap<int, QString>{{0, "imageOverview"},
                                                    {3, "imageLibrary"},
                                                    {4, "imageDiscover"},
                                                    {7, "imageTools"},
                                                    {10, "imageGallery"}}
                                     .asKeyValueRange()) {
            root->setProperty("page", page);
            QTRY_VERIFY(root->findChild<QObject *>(name));
            QCoreApplication::processEvents();
        }
        root->setProperty("painting", true);
        root->setProperty("page", 9);
        QTRY_VERIFY(root->findChild<QObject *>("imageWorkbench"));
        root->findChild<QObject *>("imagePrompt")->setProperty("text", "local test");
        root->setProperty("page", 10);
        root->setProperty("page", 9);
        QTRY_COMPARE(root->findChild<QObject *>("imagePrompt")->property("text").toString(),
                     QString("local test"));
    }
    void imageRolesAndLocalMatching() {
        TestWindow view;
        auto &pic = view.studio.images;
        const QString main = "models/images/Example/z-image-custom-gguf/0123456789ab/zit_sample-Q8_0.gguf";
        const QString enc = "models/images/Example/Parts/0123456789ab/text_encoders/qwen_3_4b.safetensors";
        const QString vae = "models/images/Example/Parts/0123456789ab/vae/ae.safetensors";
        const QString projection = "models/Example/Language/mmproj-BF16.gguf";
        const QString other = "models/Example/Language/text.gguf";
        const QStringList files{main, enc, vae, projection, other};
        const auto cleanup = qScopeGuard([&] {
            for (const auto &file : files) QFile::remove(path(file));
        });
        for (const auto &file : files) {
            QVERIFY(QDir().mkpath(QFileInfo(path(file)).absolutePath()));
            QFile f(path(file));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("fixture");
        }
        pic.scan();
        auto m = pic.suggest(main, "sd");
        QCOMPARE(m["kind"], "turbo");
        QCOMPARE(m["encoder"], enc);
        QCOMPARE(m["vae"], vae);
        QVERIFY(pic.suggest("unknown", "sd").isEmpty());
        QCOMPARE(pic.suggest("unknown","sd","turbo")["vae"], vae);
        m["engine"] = "sd";
        m["model"] = main;
        QVERIFY(pic.validate(m).isEmpty());
        m["encoder"] = vae;
        QVERIFY(!pic.validate(m).isEmpty());
        m["encoder"] = m["vae"] = projection;
        QVERIFY(pic.validate(m).contains("视觉投影"));
        m["encoder"] = m["vae"] = other;
        QVERIFY(!pic.validate(m).isEmpty());
        m["encoder"] = enc;
        m["vae"] = "models/missing.safetensors";
        QVERIFY(!pic.validate(m).isEmpty());
        QVERIFY(pic.automaticProfile(enc).isEmpty());
        QVERIFY(pic.automaticProfile(vae).isEmpty());
        QCOMPARE(pic.automaticProfile(main)["kind"], "turbo");
        QVERIFY(pic.validate(pic.automaticProfile(main)).isEmpty());
        QCOMPARE(Pictures::componentRole(enc), "encoder");
        QCOMPARE(Pictures::componentRole(vae), "vae");
        auto *w = view.window();
        w->setProperty("imageMode", true);
        w->setProperty("page", 3);
        QTRY_VERIFY(w->findChild<QObject *>("imageLibrary"));
        auto *editor = w->findChild<QObject *>("imageProfileEditor");
        QVERIFY(editor);
        m["id"] = "demo";
        m["encoder"] = m["vae"] = projection;
        QVERIFY(QMetaObject::invokeMethod(editor, "show", Q_ARG(QVariant, QVariant(m))));
        QTRY_VERIFY(editor->property("visible").toBool());
        QVERIFY(editor->property("detected").toBool());
        QCOMPARE(editor->property("selectedKind"), "turbo");
        auto *manual = editor->findChild<QObject *>("manualArchitecture");
        QVERIFY(manual && !manual->property("visible").toBool());
        QCOMPARE(manual->property("count").toInt(), 0);
        QVERIFY(editor->property("simple").toBool());
        if (!qEnvironmentVariable("STUDIO_CATALOG_SHOTS").isEmpty()) {
            QTest::qWait(150);
            QVERIFY(w->grabWindow().save(qEnvironmentVariable("STUDIO_CATALOG_SHOTS") + "/auto-model.png"));
        }
        for (QString role : {"model", "encoder", "vae"}) {
            auto *picker = editor->findChild<QObject *>("imagePicker_" + role);
            QVERIFY(picker);
            QCOMPARE(picker->property("count").toInt(), 1);
            QCOMPARE(picker->property("currentText").toString(), role == "model" ? main : role == "encoder" ? enc : vae);
        }
        QMetaObject::invokeMethod(editor, "close");
        const auto clearProfile = qScopeGuard([] { QFile::remove(path("config/pictures.json")); });
        auto *library = w->findChild<QObject *>("imageLibrary");
        QVERIFY(library->property("ready").toBool());
        QVERIFY(QMetaObject::invokeMethod(library, "choose"));
        QTRY_VERIFY(w->findChild<QObject *>("imageWorkbench"));
        QCOMPARE(pic.selectedProfile()["model"], main);
        QCOMPARE(pic.selectedProfile()["steps"], 9);
        QCOMPARE(pic.selectedProfile()["cfg"].toInt(), 1);
        QVERIFY(!pic.useLocal(main));
        auto *install = findVisual(w->contentItem(), "generateOrInstall");
        QVERIFY(install && install->property("text").toString().contains("stable-diffusion.cpp"));
    }
    void modelProxyPreference() {
        const auto original = settings();
        auto restore = qScopeGuard([&] { write("config/settings.json", original); });
        TestWindow view;
        auto *w = view.window();
        QVERIFY(w);
        w->setProperty("page", 5);
        QTRY_VERIFY(findVisual(w->contentItem(), "modelDownloadProxySwitch"));
        auto *toggle = findVisual(w->contentItem(), "modelDownloadProxySwitch");
        auto *option = toggle->parentItem();
        QVERIFY(option->property("value").toBool());
        for (bool expected : {false, true}) {
            QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
            QTRY_COMPARE(option->property("value").toBool(), expected);
            QCOMPARE(settings()["modelDownloadProxy"].toBool(), expected);
        }
    }
    void pictureService() {
        // Simulate only the engine boundary. Exercise the real HTTP, PNG and SQLite paths.
        TestWindow view;
        auto &pic = view.studio.images;
        QVERIFY(pic.suggest("unknown", "sd").isEmpty());
        QCOMPARE(pic.suggest("user/Z-Image-Turbo-Q8", "sd")["kind"], "turbo");
        QCOMPARE(pic.suggest("user/Qwen-Image-2512", "sd")["kind"], "qwen2512");
        QVERIFY(!pic.saveProfile({{"name", "Missing"}, {"kind", "qwen"}, {"engine", "sd"}, {"id", "x"}}));
        QVERIFY(QDir().mkpath(path("engines/images/sd")));
        QFile fake(path("engines/images/sd/sd-server"));
        QVERIFY(fake.open(QIODevice::WriteOnly));
        fake.write(R"PY(#!/usr/bin/python3
from http.server import HTTPServer,BaseHTTPRequestHandler
import json,sys
class Handler(BaseHTTPRequestHandler):
    def do_POST(self):
        assert self.path == "/sdapi/v1/txt2img"
        assert self.headers.get("Authorization") == "Bearer "+sys.argv[sys.argv.index("--api-key")+1]
        obj=json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        assert obj["width"]==512 and obj["prompt"]=="test"
        self.send_response(200)
        self.end_headers()
        self.wfile.write(b'{"images":["iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII="]}')
HTTPServer(("127.0.0.1",int(sys.argv[sys.argv.index("--listen-port")+1])),Handler).serve_forever()
)PY");
        fake.close();
        QVERIFY(fake.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
        QFile weight(path("models/mock.safetensors"));
        QVERIFY(weight.open(QIODevice::WriteOnly));
        weight.write("fake");
        weight.close();
        QVERIFY(pic.saveProfile({{"name", "Mock"},
                                 {"kind", "checkpoint"},
                                 {"engine", "sd"},
                                 {"id", "demo"},
                                 {"model", "models/mock.safetensors"}}));
        Map job{{"prompt", "test"}, {"width", 512}, {"height", 512}, {"profile", "demo"},
                {"steps", 5},       {"seed", 17},   {"cfg", 3}};
        auto *w = view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        w->resize(1060,710);
        w->setProperty("imageMode",true);
        w->setProperty("page",0);
        QVERIFY(pic.submit(job, 3));
        auto *queue = findVisual(w->contentItem(),"imageQueue");
        QVERIFY(queue);
        QTRY_COMPARE(queue->property("count").toInt(),3);
        QTRY_VERIFY(findVisual(queue,"queueSize0") && findVisual(queue,"queueTime1"));
        QCOMPARE(findVisual(queue,"queueSize0")->property("text").toString(),"512 × 512");
        QVERIFY(findVisual(queue,"queueTime1")->property("text").toString().startsWith("已等"));
        pic.promote(2);
        pic.cancel(2);
        QTRY_VERIFY_WITH_TIMEOUT(!pic.generating() && pic.property("jobs").toList().isEmpty(), 15000);
        QCOMPARE(pic.gallery().size(), 2);
        QVERIFY(pic.loaded());
        QCOMPARE(pic.gallery().first().toMap()["seed"].toInt(), 19);
        auto entry = pic.gallery().first().toMap();
        QVERIFY(!entry.contains("queuedAt"));
        QVERIFY(entry["seconds"].toDouble() > 0);
        QTRY_COMPARE(queue->property("count").toInt(),2);
        QTRY_VERIFY(findVisual(queue,"queueSize0") && findVisual(queue,"queueTime0"));
        QCOMPARE(findVisual(queue,"queueSize0")->property("text").toString(),"1 × 1");
        QVERIFY(findVisual(queue,"queueTime0")->property("text").toString().endsWith("秒"));
        QSignalSpy restored(&pic, &Pictures::restored);
        pic.restore(entry["url"].toUrl());
        QCOMPARE(restored.size(), 1);
        QCOMPARE(restored.first()[0].toMap()["prompt"], "test");
        pic.preset("saved", job);
        QCOMPARE(pic.property("presets").toList().size(), 1);
        pic.favorite(idOf(entry));
        QVERIFY(pic.gallery().first().toMap()["star"].toBool());
        pic.release();
        QVERIFY(!pic.loaded());
        QTcpServer reserve;
        QVERIFY(reserve.listen(QHostAddress::LocalHost, 0));
        auto port = reserve.serverPort();
        reserve.close();
        pic.listen(true, port, true, "short");
        QVERIFY(!pic.listening());
        pic.listen(true, port, false, {});
        QVERIFY(pic.listening());
        QNetworkAccessManager net;
        net.setProxy(QNetworkProxy::NoProxy);
        QNetworkRequest req{QUrl(QString("http://127.0.0.1:%1/v1/images/generations").arg(port))};
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        auto r = net.post(req, R"({"prompt":"test","size":"512x512"})");
        QTRY_VERIFY_WITH_TIMEOUT(r->isFinished(), 15000);
        QCOMPARE(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 200);
        QVERIFY(r->readAll().contains("b64_json"));
        pic.listen(false, port, false, {});
        pic.release();
        for (auto item : pic.gallery())
            pic.erase({idOf(item.toMap())});
        QVERIFY(pic.gallery().isEmpty());
        fake.remove();
        weight.remove();
    }
    void crossPlatformNavigation() {
        TestWindow view;
        auto *root = view.window();
        QVERIFY(root);
        QCOMPARE(root->property("pageCount").toInt(), 11);
        root->setProperty("page",9);
        QTRY_VERIFY(root->findChild<QObject *>("localChat"));
        QVERIFY(view.studio.chat());
        root->setProperty("page",1);
        QTRY_VERIFY(root->findChild<QObject *>("currentEngineTitle"));
        QVERIFY(!root->findChild<QObject *>("profileTool"));
        QCOMPARE(root->property("editorId"),root->property("engineId"));
        const auto original = settings();
        auto restore = qScopeGuard([&] { write("config/settings.json",original); });
        view.studio.chooseTool("llama");
        QTRY_COMPARE(root->property("engineId").toString(),QString("llama"));
        QTRY_COMPARE(root->property("draft").toMap().value("engine").toString(),QString("llama"));
        QVERIFY(!findVisual(root->contentItem(),"profile_sparseKvMemory"));
        root->setProperty("page",0);
        view.studio.chooseTool("splash");
        root->setProperty("page",1);
        QTRY_COMPARE(root->property("editorId").toString(),QString("splash"));
        QTRY_VERIFY(findVisual(root->contentItem(),"profile_sparseKvMemory"));
        QVERIFY(!root->findChild<QObject *>("profileTool"));
    }
    void stoppedCachePanel() {
#ifndef Q_OS_MACOS
        QSKIP("Splash cache ownership verification requires Darwin libproc and lsof");
#endif
        const auto original = settings();
        auto restore = qScopeGuard([&] { write("config/settings.json", original); });
        auto local = original;
        const auto root = QFileInfo(fixture.path()).canonicalFilePath() + "/cache/kv";
        local["cache"] = root;
        QVERIFY(write("config/settings.json", local));
        const auto group = root + "/" + QString(32, 'a') + "/";
        QVERIFY(QDir().mkpath(group));
        for (auto name : {"kv.records", "kv.slots", "state.records", "state.slots", "lock"}) {
            QFile f(group + name);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write("fixture"), 7);
        }
        QVERIFY(QDir().mkpath(path("engines/splash/python/bin")));
        QVERIFY(QFile::link(QStandardPaths::findExecutable("python3"), path("engines/splash/python/bin/python3")));
        QVERIFY(QFile::copy(QFileInfo(__FILE__).dir().filePath("../scripts/splash-control.py"),
                            path("engines/splash/splash-control.py")));
        TestWindow view;
        auto *w = view.window();
        QVERIFY(w && QTest::qWaitForWindowExposed(w));
        auto press = [w](QString name) {
            auto *item = findVisual(w->contentItem(), name);
            QVERIFY2(item && item->isEnabled() && item->isVisible(), qPrintable(name));
            QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier,
                              item->mapToScene(item->boundingRect().center()).toPoint());
        };
        auto files = [&] { return view.studio.property("cacheFiles").toMap(); };
        QTest::qWait(140);
        press("manageCache");
        QTRY_COMPARE(files()["disk"].toInt(), 28);
        QTest::qWait(120);
        press("clearDiskCache");
        QTRY_VERIFY(findVisual(w->contentItem(), "confirmAccept"));
        QTest::qWait(120);
        QTest::keyClick(w, Qt::Key_Escape);
        QTest::qWait(150);
        QVERIFY(QFileInfo::exists(group + "kv.slots"));
        press("clearDiskCache");
        QTest::qWait(120);
        press("confirmCancel");
        QTest::qWait(150);
        QVERIFY(QFileInfo::exists(group + "kv.slots"));
        press("clearDiskCache");
        QTest::qWait(160);
        press("confirmAccept");
        QTRY_VERIFY_WITH_TIMEOUT(files().contains("disk") && files()["disk"].toInt() == 0, 12000);
        QVERIFY(!QFileInfo::exists(group + "kv.slots"));
        QVERIFY(QFileInfo::exists(group + "lock"));
    }

    void obsoleteNetworkSettings() {
        QVERIFY(write("config/settings.json", {{"hfProxy", true}, {"githubProxy", false},
                    {"modelRepositoryProxy",true},{"inferenceToolProxy",false},{"reduceMotion",true}}));
        const auto prefs = settings();
        for (auto key : {"hfProxy","githubProxy","modelRepositoryProxy","inferenceToolProxy"})
            QVERIFY(!prefs.contains(key));
        QVERIFY(prefs["reduceMotion"].toBool());
        TestWindow view;
        QVERIFY(view.window());
        for (int page : {4,5,6,7}) {
            view.window()->setProperty("page",page);
            QVERIFY(!view.window()->findChild<QObject *>("modelRepositoryProxy"));
            QVERIFY(!view.window()->findChild<QObject *>("inferenceToolProxy"));
        }
    }
};
QTEST_MAIN(StudioUi)
#include "ui_tests.moc"

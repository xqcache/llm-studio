#include "engine/Studio.h"
#include "engine/Tools.h"
#include "energy/Power.h"
#include "network/ToolNetwork.h"
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>

// Supply matching releases without network access or modifying the installed tools.
class OfflineTools : public Tools {
    Q_OBJECT
    Q_PROPERTY(QVariantList engines READ releasesForTest CONSTANT)
  public:
    QVariantList releasesForTest() const {
        auto list = engines();
        for (auto &entry : list) {
            auto item = entry.toMap();
            if (item.value("id") != "atomic") {
                item["current"] = "v2";
                item["backup"] = "v1";
            }
            item["version"] = "v3";
            item["available"] = true;
            item["active"] = item.value("id") == "llama";
            entry = item;
        }
        return list;
    }
};

// Repeater delegates belong to the visual tree, not the page's QObject children.
static QQuickItem *toolButton(QQuickItem *item, const QString &name) {
    if (item->objectName() == name)
        return item;
    for (auto *child : item->childItems())
        if (auto *button = toolButton(child, name))
            return button;
    return nullptr;
}

class WindowsUiTest : public QObject {
    Q_OBJECT

  private slots:
    void windowsPower() {
        using namespace Energy;
        QVERIFY(systemChannels().contains("Total System Power"));
        QVERIFY(!systemChannels().contains("CPU Package Power"));
        auto power = emiWatts(0, 1, 10000000000ULL, 10000001);
        QVERIFY(power);
        QCOMPARE(*power, 36.);
        QVERIFY(!emiWatts(10, 2, 1, 3));
        QVERIFY(!emiWatts(10, 2, 20, 2));
        SYSTEM_BATTERY_STATE battery{};
        battery.BatteryPresent = battery.Discharging = TRUE;
        battery.Rate = ULONG(-24500);
        QCOMPARE(dischargeWatts(battery).value_or(0), 24.5);
        battery.AcOnLine = TRUE;
        QVERIFY(!dischargeWatts(battery));
        battery.AcOnLine = FALSE;
        battery.Rate = 0xffffffffu;
        QVERIFY(!dischargeWatts(battery));

        Sm2::Header header{0x53695748, 2, 1, 100, 44, 264, 1, 308, 316, 1};
        Sm2::Reading reading{5, 0, 0, "Total System Power", "", "W", 81.5};
        QByteArray bytes(624, 0);
        std::memcpy(bytes.data(), &header, sizeof(header));
        std::memcpy(bytes.data()+308, &reading, sizeof(reading));
        QCOMPARE(Sm2::parse(bytes, 101).value_or(0), 81.5);
        QVERIFY(!Sm2::parse(bytes, 120));
        QVERIFY(!Sm2::parse(bytes.first(610), 101));
        reading = {5, 0, 0, "GPU Power", "System Power", "W", 52.};
        std::memcpy(bytes.data()+308, &reading, sizeof(reading));
        QVERIFY(!Sm2::parse(bytes, 101));
    }

    void windowsToolProxy() {
        QNetworkAccessManager manager;
        manager.setProxy(QNetworkProxy::NoProxy);
        ToolNetwork::configure(manager);
        QVERIFY(manager.proxyFactory());
        const QNetworkProxyQuery local(QUrl("http://127.0.0.1:8080/"));
        QCOMPARE(manager.proxyFactory()->queryProxy(local).first().type(), QNetworkProxy::NoProxy);
        for (const auto &url : {"https://github.com/", "https://release-assets.githubusercontent.com/"}) {
            QNetworkRequest request{QUrl(url)};
            ToolNetwork::prepare(request);
            QVERIFY(!request.attribute(QNetworkRequest::Http2AllowedAttribute).toBool());
            QNetworkProxyQuery query(request.url());
            const auto selected = manager.proxyFactory()->queryProxy(query);
            QVERIFY(!selected.isEmpty());
            QCOMPARE(selected.first(), QNetworkProxyFactory::systemProxyForQuery(query).first());
        }
    }

    // Only run on an isolated test machine with a loopback system proxy.
    void windowsProxyTunnel() {
        auto port = qEnvironmentVariableIntValue("LLM_STUDIO_TEST_PROXY_PORT");
        if (port <= 0 || port > 65535) QSKIP("Requires a disposable proxy fixture");
        QTcpServer server;
        server.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(server.listen(QHostAddress::LocalHost, quint16(port)));
        QNetworkAccessManager net;
        ToolNetwork::configure(net);
        for (const auto &host : {"release.example.invalid", "cdn.example.invalid"}) {
            QNetworkRequest request{QUrl("https://" + QString(host) + "/tool")};
            ToolNetwork::prepare(request);
            auto reply = net.get(request);
            QTRY_VERIFY(server.hasPendingConnections());
            auto socket = server.nextPendingConnection();
            QTRY_VERIFY(socket->canReadLine());
            QVERIFY(socket->readLine().startsWith(QByteArray("CONNECT ") + host + ":443 "));
            reply->abort();
            reply->deleteLater();
        }
    }

    // Opt-in only. Run this slot alone with a local Strata model selected and stopped.
    void localStrata() {
        if (!qEnvironmentVariableIsSet("LLM_STUDIO_TEST_STRATA"))
            QSKIP("Requires an installed Strata and local weights");
        Library lib;
        Studio studio(&lib);
        Tools tools;
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("studio", &studio);
        engine.rootContext()->setContextProperty("library", &lib);
        engine.rootContext()->setContextProperty("toolsManager", &tools);
        engine.rootContext()->setContextProperty("transfer", &lib.transfer);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *root = engine.rootObjects().first();
        QCOMPARE(root->property("page").toInt(), 0);
        QCOMPARE(root->property("engineId").toString(), "strata");
        root->setProperty("page", 1);
        QVERIFY(!root->findChild<QObject *>("profileTool"));
        QCOMPARE(root->property("editorId").toString(), "strata");
        auto *power = root->findChild<QObject *>("power");
        QVERIFY(power);
        QTRY_VERIFY_WITH_TIMEOUT(studio.property("detail").toString().contains("无法连接"), 15000);
        QCOMPARE(power->property("text").toString(), "启动服务");
        QVERIFY(power->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(power, "click"));
        QTRY_VERIFY_WITH_TIMEOUT(!studio.property("changing").toBool(), 310000);
        qInfo() << studio.property("detail") << studio.chat()->property("capability");
        const auto cleanup = qScopeGuard([&] {
            if (studio.canPower() && studio.property("state").toString() != "off")
                studio.stop();
        });
        QVERIFY(studio.canRestart());
        QCOMPARE(root->property("engineId").toString(), "strata");
        QCOMPARE(root->property("editorId").toString(), "strata");
        QVERIFY(!root->property("dirty").toBool());
        root->setProperty("page", 7);
        for (const auto &spec : Registry::tools) {
            auto *install = toolButton(qobject_cast<QQuickWindow *>(root)->contentItem(), "installTool_" + spec.id);
            QVERIFY(install);
            QCOMPARE(install->property("enabled").toBool(), spec.id != "strata");
        }
        root->setProperty("page", 9);
        auto *chat = root->findChild<QObject *>("localChat");
        auto *prompt = root->findChild<QObject *>("chatPrompt");
        QVERIFY(prompt && chat);
        prompt->setProperty("text", "请只回答：你好");
        QVERIFY(QMetaObject::invokeMethod(chat, "submit"));
        QTRY_VERIFY_WITH_TIMEOUT(!studio.chat()->property("generating").toBool(), 90000);
        qInfo() << studio.chat()->property("result") << studio.chat()->property("answer");
        QVERIFY(studio.chat()->property("answer").toString().contains("你好"));
        if (studio.property("profile").toMap().value("vision").toBool()) {
            QVERIFY(studio.chat()->property("images").toBool());
            QTemporaryDir temp;
            QVERIFY(temp.isValid());
            QImage picture(256, 256, QImage::Format_RGB32);
            picture.fill(Qt::green);
            auto path = temp.filePath("sample.png");
            QVERIFY(picture.save(path));
            QVERIFY(QMetaObject::invokeMethod(studio.chat(), "clear"));
            chat->setProperty("attachment", QUrl::fromLocalFile(path));
            prompt->setProperty("text", "图中是什么颜色？用一个中文词回答。");
            QVERIFY(QMetaObject::invokeMethod(chat, "submit"));
            QTRY_VERIFY_WITH_TIMEOUT(!studio.chat()->property("generating").toBool(), 120000);
            qInfo() << studio.chat()->property("result") << studio.chat()->property("answer");
            QVERIFY(studio.chat()->property("answer").toString().contains("绿"));
        }
        QVERIFY(QMetaObject::invokeMethod(studio.chat(), "clear"));
        prompt->setProperty("text", "从一写到一百，每行写一个中文数字。");
        QVERIFY(QMetaObject::invokeMethod(chat, "submit"));
        QTRY_VERIFY_WITH_TIMEOUT(!studio.chat()->property("answer").toString().isEmpty(), 90000);
        QVERIFY(studio.chat()->property("generating").toBool());
        QVERIFY(QMetaObject::invokeMethod(studio.chat(), "cancel"));
        QCOMPARE(studio.chat()->property("result").toString(), "已取消生成");
        root->setProperty("page", 0);
        QCOMPARE(power->property("text").toString(), "停止");
        QVERIFY(QMetaObject::invokeMethod(power, "click"));
        QTRY_COMPARE_WITH_TIMEOUT(studio.property("state").toString(), "off", 15000);
        QTRY_VERIFY(power->property("enabled").toBool());
    }

    // Opt-in check of the installed Atomic r5 conflict, without changing the saved profile.
    void atomicVisionConflict() {
        if (!qEnvironmentVariableIsSet("LLM_STUDIO_TEST_ATOMIC_VISION"))
            QSKIP("Requires Atomic r5 selected with Qwen4 image input enabled");
        Library library;
        Studio studio(&library);
        Tools tools;
        const auto profile = studio.property("profile").toMap();
        QCOMPARE(profile.value("engine").toString(), "atomic");
        QVERIFY(profile.value("vision").toBool());
        QVERIFY(studio.visionStatus().contains("仅支持文本"));
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("studio", &studio);
        engine.rootContext()->setContextProperty("library", &library);
        engine.rootContext()->setContextProperty("toolsManager", &tools);
        engine.rootContext()->setContextProperty("transfer", &library.transfer);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        auto *start = window->findChild<QObject *>("power");
        auto *error = window->findChild<QObject *>("launchError");
        QVERIFY(start && error);
        QCOMPARE(start->property("text").toString(), "启动服务");
        QVERIFY(start->property("enabled").toBool());
        QSignalSpy failures(&studio, &Studio::launchFailed);
        QVERIFY(QMetaObject::invokeMethod(start, "click"));
        QTRY_VERIFY(error->property("opened").toBool());
        QVERIFY(error->property("body").toString().contains("配置图片输入"));
        if (const auto dir = qEnvironmentVariable("LLM_STUDIO_SHOTS"); !dir.isEmpty())
            QVERIFY(window->grabWindow().save(dir + "/atomic-vision.png"));
        QVERIFY(QMetaObject::invokeMethod(error, "close"));
        QTRY_VERIFY(!error->property("visible").toBool());
        QTest::qWait(3500);
        QCOMPARE(failures.count(), 1);
        QCOMPARE(studio.property("profile").toMap(), profile);
        QCOMPARE(studio.property("state").toString(), "off");
    }

    void installWhileServing() {
        QTemporaryDir home;
        QVERIFY(home.isValid());
        qputenv("LLM_STUDIO_HOME", home.path().toUtf8());
        QVERIFY(QDir().mkpath(Data::path("config/profiles")));
        QVERIFY(QDir().mkpath(LocalBackend::runtime()));
        QFile config(home.filePath("config/windows-inference.json"));
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.write(R"({"strata":{"modelId":"test"}})");
        config.close();
        Library library;
        Studio studio(&library);
        studio.chooseTool("strata");
        OfflineTools tools;
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("studio", &studio);
        engine.rootContext()->setContextProperty("library", &library);
        engine.rootContext()->setContextProperty("toolsManager", &tools);
        engine.rootContext()->setContextProperty("transfer", &library.transfer);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *root = engine.rootObjects().first();
        QCOMPARE(root->property("engineId").toString(), "strata");
        root->setProperty("page", 7);
        auto *open = root->findChild<QObject *>("installToolButton");
        auto *dialog = root->findChild<QObject *>("toolInstaller");
        auto *confirm = root->findChild<QObject *>("confirmToolInstall");
        QVERIFY(open && dialog && confirm);
        for (const auto &state : {"starting", "running", "stopping", "off"}) {
            const bool stopped = QString(state) == "off";
            studio.setProperty("changing", !stopped && QString(state) != "running");
            studio.setProperty("state", QString(state));
            QVERIFY(open->property("enabled").toBool());
            for (int i = 0; i < Registry::tools.size(); ++i) {
                const auto id = Registry::tools[i].id;
                const bool allowed = id != "llama" && (stopped || id != "strata");
                auto *install = toolButton(qobject_cast<QQuickWindow *>(root)->contentItem(), "installTool_" + id);
                auto *rollback = toolButton(qobject_cast<QQuickWindow *>(root)->contentItem(), "rollbackTool_" + id);
                QVERIFY(install && rollback);
                QCOMPARE(install->property("enabled").toBool(), allowed);
                QCOMPARE(rollback->property("enabled").toBool(), allowed && id != "atomic");
                dialog->setProperty("row", i);
                QCOMPARE(confirm->property("enabled").toBool(), allowed);
            }
        }
        tools.setProperty("busy", true);
        QVERIFY(!root->property("currentToolBusy").toBool());
        // llama is busy, but Atomic and Strata remain independently installable.
        QVERIFY(open->property("enabled").toBool());
        dialog->setProperty("row", 0);
        QVERIFY(confirm->property("enabled").toBool());
        dialog->setProperty("row", 2);
        QVERIFY(!confirm->property("enabled").toBool());
    }

    void diskLayout() {
        QTemporaryDir workspace;
        qputenv("LLM_STUDIO_HOME", workspace.path().toUtf8());
        const QString repo = "SC117/Qwen4-35B-A3B-abliterated-UD-GGUF";
        const QString base = "models/" + repo + "/";
        QVERIFY(QDir().mkpath(Data::path(base + "UD-Q4_K_M")));
        auto create = [](const QString &rel) {
            QFile file(Data::path(rel));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("gguf");
        };
        create("models/retired.gguf");
        create(base + "mmproj-BF16.gguf");
        create(base + "UD-Q4_K_M/Qwen4-UD-Q4_K_M-00001-of-00002.gguf");
        QVERIFY(Library().models().isEmpty());
        create(base + "UD-Q4_K_M/Qwen4-UD-Q4_K_M-00002-of-00002.gguf");
        Library lib;
        QCOMPARE(lib.models().size(), 1);
        const auto b = LocalBackend::configured().first();
        QCOMPARE(b.entry.value("repo").toString(), repo);
        QCOMPARE(b.entry.value("files").toList().size(), 3);
        QCOMPARE(b.entry.value("quant").toString(), "UD-Q4_K_M");
        QCOMPARE(b.model, "qwen4-ud-q4_k_m");
        QVERIFY(!b.canLaunch());
        QVERIFY(b.vision);
        QVERIFY(QDir().mkpath(b.root));
        QVERIFY(Data::write("engines/atomic-engine/studio-release.json", {{"tag", "atomic-v0.1.66-r5"}}));
        QVERIFY(b.textOnly());
        QCOMPARE(b.context, 524288);
        QVERIFY(QDir().mkpath(LocalBackend::runtime()));
        QVERIFY(QDir().mkpath(Data::path("config/profiles")));
        Tools tools;
        Studio studio(&lib);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("studio", &studio);
        engine.rootContext()->setContextProperty("library", &lib);
        engine.rootContext()->setContextProperty("toolsManager", &tools);
        engine.rootContext()->setContextProperty("transfer", &lib.transfer);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *root = engine.rootObjects().first();
        auto *start = root->findChild<QObject *>("power");
        auto *error = root->findChild<QObject *>("launchError");
        QVERIFY(start && error);
        QSignalSpy failures(&studio, &Studio::launchFailed);
        auto expectError = [&](const QString &reason) {
            QVERIFY(start->property("enabled").toBool());
            QVERIFY(QMetaObject::invokeMethod(start, "click"));
            QTRY_VERIFY(error->property("visible").toBool());
            QVERIFY2(error->property("body").toString().contains(reason), qPrintable(error->property("body").toString()));
            QVERIFY(QMetaObject::invokeMethod(error, "close"));
            QTRY_VERIFY(!error->property("visible").toBool());
            QCOMPARE(studio.property("state").toString(), "off");
        };
        expectError("未安装");
        create("engines/atomic-engine/strata-poly.exe");
        expectError("仅支持文本");
        root->setProperty("page", 1);
        QVERIFY(!root->findChild<QObject *>("profileTool"));
        for (const auto &key : {QString("modelId"), QString("port"), QString("maxContext")}) {
            QVERIFY(QMetaObject::invokeMethod(root, "edit", Q_ARG(QVariant, QVariant(key)), Q_ARG(QVariant, QVariant(""))));
            expectError(key == "port" ? "本地端口" : key == "maxContext" ? "上下文" : "模型 ID");
            QVERIFY(QMetaObject::invokeMethod(root, "reset"));
        }
        QCOMPARE(failures.count(), 5);
        QVERIFY(!QFileInfo::exists(workspace.filePath("config/windows-inference.json")));
        QVERIFY(!QFileInfo::exists(Data::path("run/studio-windows/atomic.lock")));
        auto draft = studio.property("profile").toMap();
        QCOMPARE(draft.value("vramReserve").toString(), "1024");
        draft["vramReserve"] = "2048";
        draft["threads"] = "8";
        draft["draftMode"] = "off";
        draft["port"] = 18761;
        QVERIFY(studio.save(draft));
        const auto args = LocalBackend::configured().first().workerArguments("part1", "mmproj");
        QVERIFY(args.contains("--no-draft"));
        QCOMPARE(args.value(args.indexOf("--threads") + 1), "8");
        QCOMPARE(args.value(args.indexOf("--vram-reserve-mib") + 1), "2048");
        QCOMPARE(root->property("engineId").toString(), "atomic");
        draft = studio.profiles().value("llama").toMap();
        QCOMPARE(draft.value("engine").toString(), "llama");
        QVERIFY(!draft.contains("vramReserve"));
        QCOMPARE(draft.value("threads").toString(), "auto");
        draft["gpuLayers"] = "24";
        draft["kvType"] = "q8_0";
        draft["flash"] = "off";
        QVERIFY(!studio.save(draft));
        draft["flash"] = "on";
        QVERIFY(studio.save(draft));
        const auto llama = LocalBackend::configured().at(2);
        const auto server = llama.workerArguments("part1", "mmproj");
        QCOMPARE(server.value(server.indexOf("--gpu-layers") + 1), "24");
        QCOMPARE(server.value(server.indexOf("--ctx-size") + 1), "524288");
        QCOMPARE(server.value(server.indexOf("--mmproj") + 1), "mmproj");
        QVERIFY(!server.contains("--vram-reserve-mib"));
        QCOMPARE(root->property("engineId").toString(), "atomic");
        QCOMPARE(root->property("editorId").toString(), "atomic");
        draft = studio.profiles().value("strata").toMap();
        QCOMPARE(draft.value("engine").toString(), "strata");
        QVERIFY(!draft.contains("threads"));
        QVERIFY(draft.value("localWorker").toBool());
        QCOMPARE(draft.value("modelId").toString(), "qwen4-ud-q4_k_m");
        QCOMPARE(draft.value("strataKv").toString(), "int8");
        const auto strata = LocalBackend::configured().at(1);
        QVERIFY(!strata.canLaunch());
        QVERIFY(QDir().mkpath(strata.root + "/control/python"));
        QVERIFY(QDir().mkpath(strata.root + "/control/serve"));
        create("engines/strata/strata.exe");
        create("engines/strata/control/python/python.exe");
        create("engines/strata/control/serve/server.py");
        create("engines/strata/control/setup.py");
        QVERIFY(!strata.canLaunch());
        create("engines/strata/strata-vision.exe");
        QVERIFY(strata.canLaunch());
        studio.chooseTool("strata");
        QCOMPARE(root->property("engineId").toString(), "strata");
        root->setProperty("page", 0);
        auto *power = root->findChild<QObject *>("power");
        QVERIFY(power);
        QTRY_VERIFY(power->property("enabled").toBool());
        QCOMPARE(power->property("text").toString(), "启动服务");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        root->setProperty("page", 1);
        QVERIFY(!root->findChild<QObject *>("profileTool"));
        draft["strataKv"] = "fp16";
        draft["modelId"] = "strata-service";
        draft["temperature"] = "0.2";
        QVERIFY(studio.save(draft));
        QCOMPARE(LocalBackend::configured().at(1).parameters.value("strataKv").toString(), "fp16");
        QCOMPARE(root->property("editorId").toString(), "strata");
        QCOMPARE(Data::settings().value("activeTool").toString(), "strata");
        QVERIFY(QMetaObject::invokeMethod(root, "edit", Q_ARG(QVariant, QVariant("temperature")), Q_ARG(QVariant, QVariant("0.7"))));
        QVERIFY(root->property("dirty").toBool());
        QVERIFY(QMetaObject::invokeMethod(root, "apply"));
        QVERIFY(!root->property("dirty").toBool());
        QCOMPARE(studio.property("profile").toMap().value("temperature").toString(), "0.7");
        QCOMPARE(studio.profiles().value("atomic").toMap().value("threads").toString(), "8");
        root->setProperty("page", 0);
        QCOMPARE(root->property("editorId").toString(), "strata");
        QVERIFY(power->property("enabled").toBool());
        QTcpServer occupied;
        QVERIFY(occupied.listen(QHostAddress::LocalHost));
        connect(&occupied, &QTcpServer::newConnection, this, [&] {
            auto *socket = occupied.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                socket->readAll();
                socket->write("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
            });
        });
        QVERIFY(QMetaObject::invokeMethod(root, "edit", Q_ARG(QVariant, QVariant("port")),
                                          Q_ARG(QVariant, QVariant(int(occupied.serverPort())))));
        expectError("403");
        QCOMPARE(failures.count(), 6);
        QVERIFY(occupied.isListening());
        root->setProperty("page", 1);
        QCOMPARE(root->property("editorId").toString(), "strata");
        draft = studio.profiles().value("atomic").toMap();
        QCOMPARE(draft.value("port").toInt(), 18761);
        QCOMPARE(draft.value("vramReserve").toString(), "2048");
        QCOMPARE(draft.value("temperature").toString(), "auto");
        QCOMPARE(lib.models().size(), 1);
    }

    void workspaceAndExternalService() {
        QTemporaryDir workspace;
        QVERIFY(workspace.isValid());
        qputenv("LLM_STUDIO_HOME", workspace.path().toUtf8());
        qunsetenv("LLM_STUDIO_ATOMIC_API_KEY");
        QVERIFY(QDir().mkpath(workspace.filePath("config")));
        QVERIFY(QDir().mkpath(Data::path("config/profiles")));
        QVERIFY(QDir().mkpath(LocalBackend::runtime()));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const auto api = QString("http://127.0.0.1:%1/v1").arg(server.serverPort());
        QFile config(workspace.filePath("config/windows-inference.json"));
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.write(QJsonDocument(QJsonObject{{"atomic", QJsonObject{{"apiBase", api}, {"modelId", "test-atomic"}, {"temperature", "0.5"}, {"replyLimit", "1024"}}},
                                               {"llama", QJsonObject{{"apiBase", api}, {"modelId", "test-llama"}}},
                                               {"strata", QJsonObject{{"apiBase", api}, {"modelId", "test-strata"}}}}).toJson());
        config.close();

        bool acceptsContext = true, disconnected = false;
        QByteArray requestBody;
        connect(&server, &QTcpServer::newConnection, this, [&] {
            while (auto *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, socket, [&, socket, data = QByteArray{}]() mutable {
                    data += socket->readAll();
                    const auto header = data.indexOf("\r\n\r\n");
                    if (header < 0)
                        return;
                    if (data.startsWith("POST /v1/chat/completions ")) {
                        auto parser = QRegularExpression("(?im)^content-length: (\\d+)").match(QString::fromLatin1(data.first(header)));
                        if (!parser.hasMatch() || data.size() - header - 4 < parser.captured(1).toInt())
                            return;
                        requestBody = data.mid(header + 4);
                        connect(socket, &QTcpSocket::disconnected, &server, [&] { disconnected = true; });
                        socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n");
                        socket->write(QByteArray("data: {\"choices\":[{\"delta\":{\"content\":\"中文\"}}]}\n\n"));
                        return;
                    }
                    const auto context = acceptsContext ? "524288" : "32768";
                    QByteArray body = "{}";
                    if (data.startsWith("GET /health "))
                        body = QByteArray("{\"status\":\"ok\",\"loaded\":true,\"images\":true,\"max_context\":") + context + "}";
                    else if (data.startsWith("GET /props "))
                        body = QByteArray("{\"default_generation_settings\":{\"n_ctx\":") + context +
                               "},\"modalities\":{\"vision\":true}}";
                    else if (data.startsWith("GET /v1/models "))
                        body = QByteArray("{\"data\":[{\"id\":\"test-atomic\",\"status\":{\"value\":\"loaded\"},\"context_length\":") +
                               context + ",\"architecture\":{\"input_modalities\":[\"text\",\"image\"]}},"
                               "{\"id\":\"test-llama\",\"architecture\":{\"input_modalities\":[\"text\",\"image\"]}}]}";
                    socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) +
                                  "\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
            }
        });
        Library library;
        Tools tools;
        Studio studio(&library);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("studio", &studio);
        engine.rootContext()->setContextProperty("library", &library);
        engine.rootContext()->setContextProperty("toolsManager", &tools);
        engine.rootContext()->setContextProperty("transfer", &library.transfer);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QCOMPARE(engine.rootObjects().size(), 1);
        auto *root = engine.rootObjects().first();
        QCOMPARE(root->property("page").toInt(), 0);
        QCOMPARE(root->property("pageCount").toInt(), 11);
        QVERIFY(root->property("localChat").toBool());
        QCOMPARE(studio.apiAddress(), api);
        QTRY_COMPARE(studio.property("state").toString(), QString("running"));
        QVERIFY(studio.property("detail").toString().contains("已连接现有服务"));
        QVERIFY(!studio.canPower());
        QVERIFY(!studio.canRestart());
        root->setProperty("page", 1);
        QVERIFY(!root->findChild<QObject *>("profileTool"));
        QCOMPARE(root->property("editorId").toString(), "atomic");
        QVERIFY(QMetaObject::invokeMethod(root, "edit", Q_ARG(QVariant, QVariant("temperature")), Q_ARG(QVariant, QVariant("0.7"))));
        QVERIFY(QMetaObject::invokeMethod(root, "apply"));
        QCOMPARE(studio.property("profile").toMap().value("temperature").toString(), "0.7");
        QCOMPARE(root->property("engineId").toString(), "atomic");
        QVERIFY(studio.chat()->property("ready").toBool());
        QVERIFY(!studio.canPower());
        QVERIFY(library.find("windows-atomic").value("managedExternally").toBool());
        QCOMPARE(tools.engines().size(), 3);
        QVERIFY(studio.property("resources").toMap().value("ramFree").toLongLong() > 0);
        root->setProperty("page", 7);
        auto *button = root->findChild<QObject *>("installToolButton");
        QVERIFY(button);
        QTRY_VERIFY(button->property("visible").toBool());
        QVERIFY(root->findChild<QObject *>("toolInstaller"));
        if (qEnvironmentVariableIsSet("LLM_STUDIO_CHECK_RELEASES")) {
            QVERIFY(QMetaObject::invokeMethod(button, "click"));
            QTRY_VERIFY_WITH_TIMEOUT(!tools.property("busy").toBool(), 90000);
            QCOMPARE(tools.engines().first().toMap().value("tag").toString(), "atomic-v0.1.66-r5");
            for (int row : {1, 2}) {
                tools.check(row);
                QTRY_VERIFY_WITH_TIMEOUT(!tools.property("busy").toBool(), 90000);
                QVERIFY2(tools.engines()[row].toMap().value("available").toBool(),
                         qPrintable(tools.property("status").toString()));
            }
        }
        studio.choose("windows-strata");
        QCOMPARE(studio.property("profile").toMap().value("engine").toString(), QString("atomic"));
        studio.chooseTool("strata");
        QCOMPARE(studio.property("profile").toMap().value("engine").toString(), QString("strata"));
        studio.chooseTool("atomic");
        QTRY_COMPARE(studio.property("state").toString(), QString("running"));
        auto settings = studio.property("profile").toMap();
        settings["port"] = 16501;
        QVERIFY(!studio.save(settings));
        settings = studio.property("profile").toMap();
        settings["replyLimit"] = "2048";
        QVERIFY(studio.save(settings));
        QVERIFY(studio.chat()->property("ready").toBool());
        root->setProperty("page", 9);
        auto *chat = root->findChild<QObject *>("localChat");
        QVERIFY(chat);
        auto *prompt = chat->findChild<QObject *>("chatPrompt");
        QVERIFY(prompt);
        prompt->setProperty("text", "你好");
        QVERIFY(QMetaObject::invokeMethod(chat, "submit"));
        QTRY_COMPARE(studio.chat()->property("answer").toString(), QString("中文"));
        QVERIFY(studio.chat()->property("generating").toBool());
        QCOMPARE(QJsonDocument::fromJson(requestBody).object().value("model").toString(), QString("test-atomic"));
        QVERIFY(requestBody.contains(QByteArray("你好")));
        QCOMPARE(QJsonDocument::fromJson(requestBody).object().value("max_tokens").toInt(), 2048);
        QCOMPARE(QJsonDocument::fromJson(requestBody).object().value("temperature").toDouble(), .7);
        QVERIFY(QMetaObject::invokeMethod(studio.chat(), "cancel"));
        QTRY_VERIFY(disconnected);
        QCOMPARE(studio.chat()->property("result").toString(), QString("已取消生成"));
        studio.chooseTool("llama");
        QTRY_VERIFY(studio.chat()->property("ready").toBool());
        QCOMPARE(studio.property("profile").toMap().value("engine").toString(), "llama");
        QVERIFY(studio.chat()->property("images").toBool());
        QVERIFY(!studio.canPower());
        acceptsContext = false;
        QTRY_VERIFY(!studio.chat()->property("ready").toBool());
        QVERIFY(studio.property("detail").toString().contains("服务能力与配置不符"));
        QVERIFY(!studio.chat()->property("images").toBool());
        QVERIFY(server.isListening());
        server.close();
        QTRY_VERIFY(studio.property("detail").toString().contains("无法连接推理服务"));
    }

    void interruptOnExit() {
        QTemporaryDir home;
        QVERIFY(home.isValid());
        qputenv("LLM_STUDIO_HOME", home.path().toUtf8());
        QVERIFY(QDir().mkpath(Data::path("cache/downloads")));
        QVERIFY(QDir().mkpath(LocalBackend::runtime()));
        Library library;
        Studio studio(&library);
        Tools tools;
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("studio", &studio);
        engine.rootContext()->setContextProperty("library", &library);
        engine.rootContext()->setContextProperty("toolsManager", &tools);
        engine.rootContext()->setContextProperty("transfer", &library.transfer);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        auto *resume = window->findChild<QObject *>("confirmCancel");
        auto *exit = window->findChild<QObject *>("confirmAccept");
        QVERIFY(resume && exit);
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        auto url = QString("http://127.0.0.1:%1/weight").arg(server.serverPort());
        library.transfer.begin({{"id", "test"}, {"repo", "test/weight"}},
                               {Data::Map{{"url", url}, {"size", 1000}}});
        QTRY_VERIFY(server.hasPendingConnections());
        auto *client = server.nextPendingConnection();
        QTRY_VERIFY(client->bytesAvailable() > 0);
        client->readAll();
        client->write("HTTP/1.1 200 OK\r\nContent-Length: 1000\r\n\r\npartial");
        QTRY_COMPARE(library.transfer.status().value("done").toInt(), 7);
        QVERIFY(!window->close());
        QCOMPARE(exit->property("text").toString(), "中断并退出");
        QVERIFY(QMetaObject::invokeMethod(resume, "click"));
        QVERIFY(window->isVisible());
        QVERIFY(!window->property("exitConfirmed").toBool());
        client->write("more");
        QTRY_COMPARE(library.transfer.status().value("done").toInt(), 11);
        QVERIFY(QDir().mkpath(Data::path("run/backups/strata")));
        QVERIFY(Data::write("run/backups/strata/studio-release.json", {{"version", "v0.2.30"}, {"tool", "strata"}}));
        QFile mock(Data::path("run/backups/strata/strata.exe"));
        QVERIFY(mock.open(QIODevice::WriteOnly));
        mock.close();
        tools.install(1, true);
        QVERIFY(tools.property("busy").toBool());
        QVERIFY(!window->close());
        QVERIFY(QMetaObject::invokeMethod(exit, "click"));
        QTRY_VERIFY(!window->isVisible());
        QVERIFY(!tools.property("busy").toBool());
        QTRY_COMPARE(client->state(), QAbstractSocket::UnconnectedState);
        QCOMPARE(QFileInfo(Data::path("cache/downloads/" + Data::digest(url) + ".part")).size(), 11);
        QVERIFY(mock.exists());
        QVERIFY(!QFileInfo::exists(Data::path("engines/strata")));
        QVERIFY(!QFileInfo::exists(Data::path("run/studio-windows/strata.lock")));
        QVERIFY(QDir(Data::path("cache/downloads")).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
    }
};

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() == 3 && args[1] == "--local-service")
        return LocalBackend::supervise(args[2]);
    WindowsUiTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "windows_ui_tests.moc"

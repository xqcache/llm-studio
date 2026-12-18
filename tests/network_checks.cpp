#include "engine/Tools.h"
#include "models/Library.h"
#include <QtTest>
using namespace Data;

// Optional read-only integration probe. Writes only in its private temporary root.
class NetworkChecks : public QObject {
    Q_OBJECT
    QTemporaryDir dir;
  private slots:
    void initTestCase() {
        QVERIFY(dir.isValid());
        qputenv("LLM_STUDIO_HOME", dir.path().toUtf8());
        QDir().mkpath(path("config"));
        QDir().mkpath(path("cache/metadata"));
        QVERIFY(
            write("config/settings.json", {{"modelRepositoryProxy", false}, {"inferenceToolProxy", true}}));
    }
    void proxyRouting() {
        QNetworkAccessManager client;
        const auto hf = QUrl("https://hf-mirror.com/api/models"), gh = QUrl("https://api.github.com/"),
                   resource = QUrl("https://github.com/");
        QVERIFY(configureNetwork(client, Source::Models, hf));
        QCOMPARE(client.proxy().type(), QNetworkProxy::NoProxy);
        for (auto url : {gh, resource}) {
            auto p = systemProxy(url);
            qInfo() << url.host() << p.type() << p.hostName() << p.port();
            QCOMPARE(configureNetwork(client, Source::Tools, url), p.type() != QNetworkProxy::NoProxy);
            QCOMPARE(client.proxy().type(), p.type());
        }
        QVERIFY(
            write("config/settings.json", {{"modelRepositoryProxy", true}, {"inferenceToolProxy", false}}));
        QVERIFY(configureNetwork(client, Source::Tools, gh));
        QCOMPARE(client.proxy().type(), QNetworkProxy::NoProxy);
        QCOMPARE(configureNetwork(client, Source::Models, hf),
                 systemProxy(hf).type() != QNetworkProxy::NoProxy);
        QVERIFY(
            write("config/settings.json", {{"modelRepositoryProxy", false}, {"inferenceToolProxy", true}}));
    }
    void discoverAuthor() {
        Library lib;
        QSignalSpy searched(&lib,&Library::searchCompleted);
        lib.search("Qwen4-35B-A3B","unsloth");
        QTRY_VERIFY_WITH_TIMEOUT(!lib.property("busy").toBool(),25000);
        QVERIFY2(!searched.isEmpty(),qPrintable(lib.property("notice").toString()));
        const auto results=lib.property("results").toList();
        QVERIFY(!results.isEmpty());
        for (const auto &v:results)
            QVERIFY(v.toMap()["repo"].toString().startsWith("unsloth/",Qt::CaseInsensitive));
        lib.checkCards("unsloth");
        QTRY_VERIFY_WITH_TIMEOUT(!lib.checkingCards(),45000);
        bool checked=false;
        for (const auto &v:lib.property("results").toList()) checked |= v.toMap()["checked"].toBool();
        QVERIFY(checked);
    }
    void github() {
        Tools tools;
        QSignalSpy spy(&tools, &Tools::message);
        tools.check(0);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() > 0, 27000);
        auto e = tools.engines().first().toMap();
        qInfo() << spy.first() << e["url"];
        QVERIFY(e["sha256"].toString().size() == 64);
    }
    void llamaMetadata() {
        Tools tools;
        QSignalSpy spy(&tools, &Tools::message);
        tools.check(1);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() > 0, 90000);
        const auto e = tools.engines().at(1).toMap();
        qInfo() << spy.first() << e["url"];
        QCOMPARE(e["sha256"].toString().size(),64);
        QVERIFY(e["url"].toString().endsWith("-bin-macos-arm64.tar.gz"));
        QVERIFY(e["available"].toBool());
    }
    void draftMetadata() {
        const Map local{{"repo","SC117/Qwen4-35B-A3B-abliterated-UD-GGUF"},{"id","sample"}};
        QVERIFY(write("config/models.json",{{"models",List{local}}}));
        auto clean = qScopeGuard([]{ QFile::remove(path("config/models.json")); });
        Library lib;
        QSignalSpy results(&lib,&Library::draftResults);
        QSignalSpy errors(&lib,&Library::message);
        lib.refreshCatalog();
        QTRY_COMPARE_WITH_TIMEOUT(lib.property("catalogStatus").toString(),QString("ready"),27000);
        QCOMPARE(lib.draftMatches().value("sample").toMap().value("repo").toString(),
                 "incoai/Qwen4-35B-A3B-DFlash2");
        lib.searchDrafts("Qwen4");
        QTRY_VERIFY_WITH_TIMEOUT(results.count() || errors.count(),27000);
        QCOMPARE(results.size(),1);
        const auto repo = lib.suggestedDraft("Qwen4-35B-A3B");
        QVERIFY(results.first().first().toStringList().contains(repo));
        lib.inspectDraft(repo);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.draftPreview().isEmpty() || errors.count(),27000);
        QCOMPARE(lib.draftPreview().value("repo").toString(),repo);
        QCOMPARE(lib.draftPreview().value("files").toList().size(),2);
        QVERIFY(!lib.transfer.busy());
    }
    void xiaomiMetadata() {
        Library lib;
        QSignalSpy result(&lib, &Library::showVariants);
        QSignalSpy errors(&lib, &Library::message);
        lib.inspect("prithivMLmods/Xiaomi-OCR-0-GGUF");
        QTRY_VERIFY_WITH_TIMEOUT(result.count() || errors.count(), 27000);
        if (!errors.isEmpty())
            qInfo() << errors.first();
        QCOMPARE(result.size(), 1);
        Map m;
        for (const auto &option : lib.property("variants").toList())
            if (option.toMap().value("quant") == "BF16")
                m = option.toMap();
        QCOMPARE(m.value("quant").toString(), "BF16");
        QVERIFY(!m.contains("draft"));
        auto files = m.value("files").toList();
        QCOMPARE(files.size(), 2);
        QCOMPARE(files.first().toMap().value("path").toString(), "prithivMLmods/Xiaomi-OCR-0-GGUF/Xiaomi-OCR-0.BF16.gguf");
        QCOMPARE(files.last().toMap().value("path").toString(), "prithivMLmods/Xiaomi-OCR-0-GGUF/Xiaomi-OCR-0.mmproj-bf16.gguf");
        for (const auto &file : files)
            QCOMPARE(file.toMap().value("sha256").toString().size(), 64);
    }
    void mirror() {
        QVERIFY(
            write("config/settings.json", {{"modelRepositoryProxy", true}, {"inferenceToolProxy", true}}));
        Library lib;
        QSignalSpy result(&lib, &Library::showVariants);
        QSignalSpy errors(&lib, &Library::message);
        lib.inspect("SC117/Qwen4-35B-A3B-abliterated-UD-GGUF");
        QTRY_VERIFY_WITH_TIMEOUT(result.count() || errors.count(), 27000);
        if (!errors.isEmpty())
            qInfo() << errors.first();
        QCOMPARE(result.size(), 1);
        auto list = lib.property("variants").toList();
        bool found = false;
        for (auto v : list) {
            auto m = v.toMap();
            if (m["quant"].toString() == "UD-Q4_K_M") {
                QCOMPARE(m["bytes"].toLongLong(), 35184587040LL);
                QCOMPARE(m["files"].toList().size(), 3);
                found = true;
            }
        }
        QVERIFY(found);
    }
};
QTEST_GUILESS_MAIN(NetworkChecks)
#include "network_checks.moc"

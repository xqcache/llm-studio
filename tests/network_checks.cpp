#include "engine/Tools.h"
#include "images/ImageRelease.h"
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
        QNetworkProxyFactory::setUseSystemConfiguration(true);
        QVERIFY(QNetworkProxyFactory::usesSystemConfiguration());
    }
    void cachedQuantizations() {
        Library lib;
        auto &versions = static_cast<Discovery *>(lib.feed())->versions;
        const QString repo = "AtomicChat/Qwen4-35B-A3B-Uncensored-GGUF";
        QSignalSpy opened(&lib, &Library::showVariants);
        versions.prime({Map{{"repo", repo}}});
        QTRY_VERIFY_WITH_TIMEOUT(versions.contains(repo), 25000);
        QCOMPARE(opened.count(), 0);
        QElapsedTimer elapsed;
        elapsed.start();
        lib.inspect(repo);
        QCOMPARE(opened.count(), 1);
        const auto options = lib.property("variants").toList();
        qInfo() << "Cached versions" << options.size() << "ms" << elapsed.elapsed();
        QVERIFY(!options.isEmpty());
        QVERIFY(!lib.property("busy").toBool());
        QVERIFY(!lib.transfer.busy());
    }
    void discoverFiltered() {
        for (bool images : {true, false}) {
            List rows;
            ModelCards cards;
            Discovery feed(images, rows, cards);
            feed.ensure();
            QTRY_VERIFY_WITH_TIMEOUT(!feed.loading(), 25000);
            QVERIFY2(feed.more(), qPrintable(feed.error()));
            feed.setFilter({}, 1);
            const int before = feed.rowCount();
            QVERIFY(!feed.loading());
            feed.next(8);
            QTRY_VERIFY_WITH_TIMEOUT(!feed.loading(), 90000);
            QVERIFY2(feed.error().isEmpty(), qPrintable(feed.error()));
            qInfo() << (images ? "Image" : "Language") << before << "->" << feed.rowCount()
                    << "matched in" << feed.totalCount() << "repositories";
            QVERIFY(feed.rowCount() >= before + 8 || feed.totalCount() >= 312 || !feed.more());
        }
    }
    void discoverPages() {
        for (bool images : {false, true}) {
            List rows;
            ModelCards cards;
            Discovery feed(images, rows, cards);
            feed.ensure();
            QTRY_VERIFY_WITH_TIMEOUT(!feed.loading(), 25000);
            QVERIFY2(feed.more() && !rows.isEmpty(), qPrintable(feed.property("error").toString()));
            const auto first = rows.size();
            feed.next();
            feed.next();
            QTRY_VERIFY_WITH_TIMEOUT(!feed.loading(), 25000);
            QVERIFY2(rows.size() > first, qPrintable(feed.property("error").toString()));
            QSet<QString> ids;
            for (const auto &entry : std::as_const(rows))
                ids.insert(entry.toMap()["repo"].toString().toLower());
            QCOMPARE(ids.size(), rows.size());
            qInfo() << (images ? "Image" : "Language") << first << rows.size();
            const auto byDownloads = rows;
            feed.selectOrder(true);
            QVERIFY(rows.isEmpty());
            QTRY_VERIFY_WITH_TIMEOUT(!feed.loading(), 25000);
            QVERIFY2(!rows.isEmpty() && !rows.first().toMap()["modified"].toString().isEmpty(),
                     qPrintable(feed.property("error").toString()));
            const auto byDate = rows;
            feed.selectOrder(false);
            QVERIFY(!feed.loading());
            QCOMPARE(rows, byDownloads);
            feed.selectOrder(true);
            QVERIFY(!feed.loading());
            QCOMPARE(rows, byDate);
        }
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
    void imageReleasePages() {
        QNetworkAccessManager net;
        for (auto engine : {"mlx", "sd"}) {
            QVariantMap asset;
            QString error;
            auto *lookup = new ImageRelease::Lookup(net,engine,[&](QVariantMap a,QString e){
                asset=a;
                error=e;
            });
            lookup->start();
            QTRY_VERIFY_WITH_TIMEOUT(!asset.isEmpty() || !error.isEmpty(),85000);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            qInfo() << engine << asset["version"] << asset["size"] << asset["source"];
            QCOMPARE(asset["sha256"].toString().size(),64);
            QVERIFY(asset["size"].toLongLong()>0);
            QCOMPARE(asset["source"].toString(),QString("官网发布页"));
        }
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

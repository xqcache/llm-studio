#include <QtTest>
#include <QtSql>
#include "core/Data.h"
#include "engine/LlamaRelease.h"
#include "core/Workspace.h"
#include "monitor/Usage.h"
#include "monitor/Counters.h"
#include "energy/Energy.h"
using namespace Data;
class Checks : public QObject {
    Q_OBJECT
  private slots:
#ifdef Q_OS_MACOS
    void llamaReleasePage() {
        const auto spec = *Registry::find("llama");
        const QByteArray link = R"(<li><a href="/ggml-org/llama.cpp/releases/download/v1.2.0/nightly-tag.txt">tag</a>)";
        const auto hash = "<span>sha256:" + QCryptographicHash::hash("b1234",QCryptographicHash::Sha256).toHex() + "</span></li>";
        auto parse = [&](QByteArray row) { return LlamaRelease::pageAsset(spec,"v1.2.0",row); };
        auto marker = parse(link + hash);
        QCOMPARE(LlamaRelease::pinnedTag(marker,"b1234"),QString("b1234"));
        QVERIFY(LlamaRelease::pinnedTag(marker,"b1235").isEmpty());
        QVERIFY(parse(link + "</li><li>" + hash).isEmpty());
        QVERIFY(parse(link + hash + link + hash).isEmpty());
        QVERIFY(parse(link + "</li>").isEmpty());
        const QByteArray pkg = R"(<li><a href="/ggml-org/llama.cpp/releases/download/b1234/llama-b1234-bin-macos-arm64.tar.gz">pkg</a>)";
        QVERIFY(!LlamaRelease::pageAsset(spec,"b1234",pkg + hash).isEmpty());
        QVERIFY(LlamaRelease::pageAsset(spec,"b1235",pkg + hash).isEmpty());
        QVERIFY(LlamaRelease::pageAsset(spec,"b1234",QByteArray(pkg).replace("arm64","x64") + hash).isEmpty());
    }
    void llamaStableBuild() {
        const auto spec = *Registry::find("llama");
        const auto makeRelease = [&](QString tag, QString name, QByteArray data, bool pre) {
            const auto sha = QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex();
            QJsonObject file{{"name",name},{"size",int(data.size())},{"digest","sha256:" + QString::fromLatin1(sha)},
                             {"browser_download_url",spec.release + "download/" + tag + "/" + name}};
            return QJsonObject{{"tag_name",tag},{"draft",false},{"prerelease",pre},{"assets",QJsonArray{file}}};
        };
        const auto stable = makeRelease("v1.2.0","nightly-tag.txt","b13368\n",false);
        const auto marker = LlamaRelease::asset(spec,stable);
        QVERIFY(marker.value("marker").toBool());
        const auto tag = LlamaRelease::pinnedTag(marker,"b13368\n");
        QCOMPARE(tag,QString("b13368"));
        QCOMPARE(QUrl(spec.endpoint).resolved(QUrl("tags/" + tag)).toString(),
                 QString("https://api.github.com/repos/ggml-org/llama.cpp/releases/tags/b13368"));
        QVERIFY(LlamaRelease::pinnedTag(marker,"b13369\n").isEmpty());
        auto bad = LlamaRelease::asset(spec,makeRelease("v1.3.1","nightly-tag.txt","../bad",false));
        QVERIFY(LlamaRelease::pinnedTag(bad,"../bad").isEmpty());
        const auto nightly = makeRelease(tag,"llama-b13368-bin-macos-arm64.tar.gz","fixture",true);
        QVERIFY(LlamaRelease::asset(spec,nightly).isEmpty());
        QVERIFY(LlamaRelease::asset(spec,nightly,"b13369").isEmpty());
        const auto result = LlamaRelease::asset(spec,nightly,tag);
        QCOMPARE(result.value("version").toString(),tag);
        QCOMPARE(result.value("sha256").toString(),digest("fixture"));
        auto classic = nightly;
        classic["prerelease"] = false;
        QVERIFY(!LlamaRelease::asset(spec,classic).isEmpty());
        classic["draft"] = true;
        QVERIFY(LlamaRelease::asset(spec,classic,tag).isEmpty());
        auto file = nightly["assets"].toArray().first().toObject();
        for (const auto key : {"digest","browser_download_url","name","size"}) {
            auto changed = nightly;
            auto asset = file;
            asset.remove(key);
            changed["assets"] = QJsonArray{asset};
            QVERIFY(LlamaRelease::asset(spec,changed,tag).isEmpty());
        }
    }
#endif
    void workspaceMove() {
        QTemporaryDir sandbox;
        QVERIFY(sandbox.isValid());
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,sandbox.path()+"/prefs");
        const QString source = sandbox.path()+"/old", target = sandbox.path()+"/新 目录";
        qputenv("LLM_STUDIO_HOME",source.toUtf8());
        for (const auto dir : {"config/profiles","models","run/studio-windows","engines/splash/python","cache","build"})
            QVERIFY(QDir().mkpath(path(dir)));
        QVERIFY(QDir().mkpath(target));
        QVERIFY(write("config/settings.json",{{"models",path("models")},{"cache",sandbox.path()+"/elsewhere"}}));
        QVERIFY(write("models/model.gguf",{{"part",123}}));
        QVERIFY(write("build/untouched",{{"keep",true}}));
        QVERIFY(write("engines/splash/python/binary",{{"valid",true}}));
#ifdef Q_OS_MACOS
        QVERIFY(QFile::link(path("engines/splash/python/binary"),path("engines/splash/python/python3")));
#endif
        QVERIFY(History::count("llama","id",{{"prefill_input_tokens",10}},true));
        History::closeForMove();
        QVERIFY(saveHome(source));
        QCOMPARE(savedHome(),source);
        QPromise<QString> progress;
        progress.start();
        QVERIFY(!WorkspaceMove(path("cache")).copy(progress).isEmpty());
        QFile occupied(target+"/other");
        QVERIFY(occupied.open(QIODevice::WriteOnly));
        occupied.close();
        QVERIFY(!WorkspaceMove(target).copy(progress).isEmpty());
        QVERIFY(occupied.remove());
        QPromise<QString> canceled;
        canceled.start();
        canceled.future().cancel();
        QVERIFY(!WorkspaceMove(target).copy(canceled).isEmpty());
        QCOMPARE(savedHome(),source);
        WorkspaceMove job(target);
        QCOMPARE(job.copy(progress),QString());
        QCOMPARE(savedHome(),QDir(target).canonicalPath());
        QCOMPARE(home(),source);
        QVERIFY(!QFile::exists(target+"/build/untouched"));
        QVERIFY(QFile::exists(target+"/data/studio.db"));
        QVERIFY(QFile::exists(path("models/model.gguf")));
        QCOMPARE(sha(path("models/model.gguf")),sha(target+"/models/model.gguf"));
#ifdef Q_OS_MACOS
        QCOMPARE(QFileInfo(target+"/engines/splash/python/python3").canonicalFilePath(),QFileInfo(target+"/engines/splash/python/binary").canonicalFilePath());
#endif
        QFile prefs(target+"/"+QDir(source).relativeFilePath(path("config/settings.json")));
        QVERIFY(prefs.open(QIODevice::ReadOnly));
        const auto config=QJsonDocument::fromJson(prefs.readAll()).object();
        QCOMPARE(config["models"].toString(),QDir(target).canonicalPath()+"/models");
        QCOMPARE(config["cache"].toString(),sandbox.path()+"/elsewhere");
        QVERIFY(write("models/new-file",{{"new",1}}));
        QVERIFY(!job.trashOriginals().isEmpty());
        QVERIFY(QFileInfo::exists(path("models/new-file")));
        qunsetenv("MODELISLE_HOME");
        qunsetenv("LLM_STUDIO_HOME");
        QVERIFY(initializeHome());
        QCOMPARE(home(),QDir(target).canonicalPath());
        QVERIFY(!homeOverridden());
        progress.finish();
    }
    void longHistory() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LLM_STUDIO_HOME",dir.path().toUtf8());
        QVERIFY(QDir().mkpath(path("run/usage")));
        Map old, hours;
        for (int i=0;i<17520;++i)
            old[QDate(2020,1,1).addDays(i/24).toString(Qt::ISODate)+QString("T%1").arg(i%24,2,10,QChar('0'))]=List{10,2,0,1};
        QVERIFY(write("run/usage/atomic.json",{{"hours",old}}));
        qint64 rev=-1;
        QVERIFY(History::usage("atomic",hours,rev));
        QCOMPARE(hours.size(),17520);
        QVERIFY(History::count("atomic","a",{{"prefill_input_tokens",15}},true));
        QVERIFY(History::usage("atomic",hours,rev));
        QCOMPARE(hours.size(),17521);
        QCOMPARE(Usage::report(hours,QDate(2020,1,1),2,0)["total"].toLongLong(),366*24*12);
    }
    void incrementalPower() {
        using namespace Energy;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LLM_STUDIO_HOME",dir.path().toUtf8());
        const QDateTime t(QDate(2026,6,12),QTime(21,59,59));
        auto prev = t.addSecs(-70);
        QVERIFY(History::machine(t.addSecs(-65),150.,prev,true));
        prev = t.addSecs(-9);
        QVERIFY(History::machine(t.addSecs(-8),19.,prev,true));
        QVERIFY(History::machine(t.addSecs(-6),21.,prev,true));
        QVERIFY(History::machine(t.addSecs(-4),100.,prev,false));
        QVERIFY(History::machine(t.addSecs(1),200.,prev,true));
        Map state{{"id","splash-1"},{"engine","splash"},{"model","m"},{"version",1}};
        History::lockBaseline(state,t.toMSecsSinceEpoch());
        History::lockBaseline(state,t.addSecs(2).toMSecsSinceEpoch());
        QCOMPARE(state.value("systemBaselineW").toDouble(),20.);
        Meter meter(state,{});
        meter.add({t,0,{},{},Load{}});
        meter.add({t.addSecs(2),2,1.,68.,Load{12,10},{},110.8});
        QCOMPARE(meter.snapshot["live"].toMap()["watts"].toDouble(),90.8);
        meter.add({t.addSecs(4),2,{},{},{},{},30.});
        QCOMPARE(meter.snapshot["live"].toMap()["watts"].toDouble(),10.);
        meter.add({t.addSecs(6),2,1.,68.,{},{},16.});
        QCOMPARE(meter.snapshot["live"].toMap()["watts"].toDouble(),0.);
        meter.add({t.addSecs(8),2,4.,{},{},{}});
        QCOMPARE(meter.snapshot["live"].toMap()["watts"].toDouble(),2.);
        QVERIFY(History::save(meter.snapshot));
        Map saved;
        QVERIFY(History::restore("splash-1",saved));
        QCOMPARE(saved["systemBaselineW"].toDouble(),20.);
        const auto total=report({saved},"m","splash-1",t.date())["today"].toMap();
        QCOMPARE(total["wh"].toDouble(),205.6/3600.);
        QCOMPARE(total["peakW"].toDouble(),90.8);
        QCOMPARE(total["bands"].toMap()["87"].toDouble(),90.8/3600.);
        QCOMPARE(total["bands"].toMap()["88"].toDouble(),114.8/3600.);
        QVERIFY(History::legacySystemDays().isEmpty());
        Map empty;
        History::lockBaseline(empty,t.addSecs(70).toMSecsSinceEpoch());
        QVERIFY(empty.isEmpty());
    }

    void independentPower() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LLM_STUDIO_HOME",dir.path().toUtf8());
        QDateTime previous;
        const QDateTime at(QDate(2026,5,12),QTime(21,59,59));
        QVERIFY(History::machine(at,90.,previous));
        QVERIFY(History::machine(at.addSecs(4),90.,previous));
        auto overlap = at;
        QVERIFY(History::machine(at.addSecs(4),90.,overlap));
        QVERIFY(History::machine(at.addSecs(50),90.,previous));
        List rows;
        qint64 revision=0;
        QVERIFY(History::changes("machine",revision,rows));
        QCOMPARE(rows.size(),1);
        const auto day=rows.first().toMap()["days"].toMap()["2026-05-12"].toMap();
        QCOMPARE(day["systemWh"].toDouble(),0.1);
        QCOMPARE(day["systemBands"].toMap()["87"].toDouble(),0.025);
        QCOMPARE(day["systemBands"].toMap()["88"].toDouble(),0.075);
        QVERIFY(History::legacySystemDays().isEmpty());
    }
    void historyDatabase() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("LLM_STUDIO_HOME",dir.path().toUtf8());
        QVERIFY(QDir().mkpath(path("run/usage")));
        QVERIFY(QDir().mkpath(path("run/energy")));
        Map cursor{{"prefill_input_tokens",10},{"decode_output_tokens",2}};
        Map old{{"hours",Map{{"2025-11-30-12",List{10,2,0,1}}}},{"session","a"},{"cursor",cursor}};
        QVERIFY(write("run/usage/llama.json",old));
        qint64 rev=-1;
        Map hours;
        QVERIFY(History::usage("llama",hours,rev));
        QCOMPARE(hours["2025-11-30T12"].toList()[0].toInt(),10);
        cursor["prefill_input_tokens"]=18;
        QVERIFY(History::count("llama","a",cursor,true));
        QVERIFY(History::count("llama","a",cursor,true));
        QVERIFY(History::usage("llama",hours,rev));
        qint64 total=0;
        for (auto &v : std::as_const(hours)) total+=v.toList().first().toLongLong();
        QCOMPARE(total,18);
        QCOMPARE(read("run/usage/llama.json"),old);
        const QString id="llama-2-4-6";
        Map snapshot{{"engine","llama"},{"id",id},{"version",1},{"model","sample"},
                     {"days",Map{{"2025-11-30",Map{{"systemWh",9.5}}}}}};
        QVERIFY(write("run/energy/"+id+".json",snapshot));
        Map restored;
        QVERIFY(History::restore(id,restored));
        QCOMPARE(restored,snapshot);
        snapshot["timeMs"]=123;
        snapshot["live"]=Map{{"systemW",50},{"watts",12}};
        QVERIFY(History::save(snapshot));
        QVERIFY(History::save(snapshot));
        qint64 stamp=0;
        List sessions;
        QVERIFY(History::changes("llama",stamp,sessions));
        QCOMPARE(sessions.size(),1);
        QCOMPARE(sessions.first().toMap(),snapshot);
        sessions.clear();
        QVERIFY(History::changes("llama",stamp,sessions));
        QVERIFY(sessions.isEmpty());
        History::sample("llama","sample",{{"speed",5},{"kv",500}});
        auto db=QSqlDatabase::addDatabase("QSQLITE","verify");
        db.setDatabaseName(path("data/studio.db"));
        QVERIFY(db.open());
        for (auto table : {"performance_samples","cache_stats","power_samples","energy_daily","inference_sessions"}) {
            QSqlQuery q(db);
            QVERIFY(q.exec(QString("SELECT COUNT(*) FROM ")+table));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(),1);
        }
        QSqlQuery check("PRAGMA integrity_check",db);
        QVERIFY(check.next());
        QCOMPARE(check.value(0).toString(),QString("ok"));
        db.close();
    }
    void timeBands() {
        using namespace Energy;
        Meter meter({{"model","m"}}, List{1.,1.,1.,1.,1.});
        const QDateTime t(QDate(2026,3,1), QTime(21,59,59));
        meter.add({t,0,{},{},Load{},50.});
        meter.add({t.addSecs(4),4,4.,40.,Load{5,8},50.});
        auto day = meter.snapshot["days"].toMap().first().toMap();
        QCOMPARE(day["systemBands"].toMap()["87"].toDouble(),50./3600.);
        QCOMPARE(day["systemBands"].toMap()["88"].toDouble(),150./3600.);
        QCOMPARE(day["input"].toLongLong(),5);
        auto all = report({meter.snapshot},"m","",t.date())["all"].toMap();
        QCOMPARE(all["bands"].toMap()["87"].toDouble(),10./3600.);
        QCOMPARE(all["bands"].toMap()["88"].toDouble(),30./3600.);
    }
    void dualPower() {
        using namespace Energy;
        Meter meter({},List{2.,2.,2.,2.,2.});
        auto t=QDateTime(QDate(2026,2,28),QTime(23,59,59));
        meter.add({t,0,{},{},Load{},50.});
        meter.add({t.addSecs(2),2,4.,20.,Load{1,10},50.});
        auto snapshot=meter.snapshot;
        auto live=snapshot["live"].toMap();
        QCOMPARE(live["watts"].toDouble(),10.);
        QCOMPARE(live["systemW"].toDouble(),50.);
        auto days=snapshot["days"].toMap();
        QCOMPARE(days.size(),2);
        for (auto v:days) {
            QCOMPARE(v.toMap()["systemWh"].toDouble(),50./3600);
            QCOMPARE(v.toMap()["peakW"].toDouble(),10.);
        }
        snapshot["model"]="m";
        auto result=report({snapshot},"m","",t.addSecs(2).date());
        QCOMPARE(result["month"].toMap()["seconds"].toDouble(),1.);
        meter.add({t.addSecs(4),2,{},18.,{},{}});
        live=meter.snapshot["live"].toMap();
        QVERIFY(!live.contains("systemW") && !live.contains("watts"));
        QCOMPARE(live["systemGpuW"].toDouble(),9.);
        meter.add({t.addSecs(6),2,{},{},{},45.});
        QVERIFY(!meter.snapshot["live"].toMap().contains("watts"));
    }

    void llamaPrometheus() {
        auto data = Counters::llama("# HELP ignored\nllamacpp:prompt_tokens_total 100\n"
            "llamacpp:tokens_predicted_total 25\nllamacpp:tokens_predicted_seconds_total 0.5\n"
            "llamacpp:prompt_seconds_total 0.1\nllamacpp:requests_processing 1\n");
        QCOMPARE(Usage::average(data,false).toDouble(),50.);
        QCOMPARE(Usage::average(data,true).toDouble(),1000.);
        QVERIFY(data["busy"].toBool());
        QVERIFY(Counters::llama("llamacpp:prompt_tokens_total NaN").isEmpty());
    }

    void energyMeter() {
        using namespace Energy;
        Meter meter({}, List{1., 1., 1., 1., 1.});
        const QDateTime now(QDate(2026, 1, 1), QTime(12, 0));
        meter.add({now, 0, {}, {}, Load{200, 100}});
        QVERIFY(!meter.snapshot.contains("live"));
        meter.add({now.addSecs(2), 2, 2., 22., Load{200, 200}});
        auto live = meter.snapshot["live"].toMap();
        QCOMPARE(live["watts"].toDouble(), 11.);
        QCOMPARE(live["gpuW"].toDouble(), 10.);
        meter.add({now.addSecs(4), 2, 2., 202., Load{200, 200}});
        QCOMPARE(meter.snapshot["live"].toMap()["gpuW"].toDouble(), 0.);
        meter.add({now.addSecs(6), 2, 2., 200., Load{0, 0}});
        QVERIFY(!meter.snapshot["live"].toMap().contains("gpuW"));
        meter.add({now.addSecs(8), 2, 2., {}, Load{10, 0}});
        meter.add({now.addSecs(86), 78, 600., 2000., Load{99, 50}});
        QVERIFY(!meter.snapshot.contains("live"));
        auto day = meter.snapshot["days"].toMap().first().toMap();
        QCOMPARE(day["gpuWh"].toDouble(), 20. / 3600.);
        QCOMPARE(day["cpuWh"].toDouble(), 8. / 3600.);
        QCOMPARE(day["output"].toLongLong(), 100);
        QCOMPARE(day["input"].toLongLong(), 10);
        QCOMPARE(day["seconds"].toDouble(), 8.);
        QCOMPARE(day["partialSec"].toDouble(), 4.);
    }
    void energyCalibration() {
        using namespace Energy;
        Meter meter({{"id", "s1"}, {"model", "m"}}, {});
        auto start = QDateTime(QDate(2025, 12, 31), QTime(23, 59, 59));
        meter.add({start, 0, {}, {}, Load{}});
        meter.add({start.addSecs(2), 2, 2., 22., Load{60, 40}});
        QVERIFY(meter.snapshot["pending"].toBool());
        for (int i = 2; i <= 6; ++i)
            meter.add({start.addSecs(i * 2), 2, 0., 2., Load{60, 40}});
        QVERIFY(!meter.snapshot.contains("pending"));
        auto second = meter.snapshot;
        second["id"] = "s2";
        auto another = meter.snapshot;
        another["model"] = "m2";
        const auto report1 = report({meter.snapshot, second, another}, "m", "s1", QDate(2026, 1, 1));
        auto session = report1["session"].toMap();
        QCOMPARE(session["wh"].toDouble(), 22. / 3600.);
        QCOMPARE(session["bands"].toMap()["95"].toDouble(),11./3600.);
        QCOMPARE(session["bands"].toMap()["0"].toDouble(),11./3600.);
        QCOMPARE(session["perMillion"].toDouble(), 22. / 3600. * 10000);
        QCOMPARE(report1["today"].toMap()["wh"].toDouble(), 22. / 3600.);
        QCOMPARE(report1["week"].toMap()["wh"].toDouble(), 44. / 3600.);
        QCOMPARE(report1["year"].toMap()["wh"].toDouble(), 22. / 3600.);
        QCOMPARE(report1["bars"].toList().size(), 7);
        QVERIFY(!session["pending"].toBool());
        QCOMPARE(report({meter.snapshot}, "m", "s1", QDate(2026, 1, 5))["week"].toMap()["wh"].toDouble(), 0.);
    }
    void energyStatus() {
        using namespace Energy;
        Map status{{"ready", true},
                   {"instance", Map{{"pid", 243}}},
                   {"metrics", Map{{"prefill_input_tokens", 120},
                                   {"decode_output_tokens", 90},
                                   {"prefill_wall_ms", 250},
                                   {"decode_wall_ms", 500}}},
                   {"scheduler", Map{{"prefilling", 1}}}};
        auto first = Load::fromStatus(status, 243);
        QVERIFY(first && first->busy);
        QCOMPARE(first->input, 120);
        QVERIFY(!Load::fromStatus(status, 244));
        status["ready"] = false;
        QVERIFY(!Load::fromStatus(status, 243));
        QVERIFY(sessionId("splash", {}).isEmpty());
    }
    void average() {
        Map m{{"decode_output_tokens", 1500},
              {"decode_wall_ms", 12500.0},
              {"prefill_input_tokens", 4500},
              {"prefill_wall_ms", 1000}};
        QVERIFY(!Usage::realtime(m, {}, false).isValid());
        auto previous = m;
        previous["decode_output_tokens"] = 1410;
        previous["decode_wall_ms"] = 12000.0;
        QCOMPARE(Usage::realtime(m, previous, false).toDouble(), 180.);
        QCOMPARE(Usage::realtime(m, m, false).toDouble(), 0.);
        QVERIFY(!Usage::realtime(previous, m, false).isValid());
        QCOMPARE(Usage::average(m, false).toDouble(), 120.);
        QCOMPARE(Usage::average(m, true).toDouble(), 4500.);
        m["decode_wall_ms"] = 0;
        QVERIFY(!Usage::average(m, false).isValid());
        QVERIFY(!Usage::average({}, true).isValid());
    }
    void periods() {
        QDate day(2026, 1, 1);
        Map hours{{"2025-12-28T22", List{99, 1, 33, 1}},
                  {"2025-12-29T00", List{10, 2, 5, 1}},
                  {"2025-12-31T23", List{50, 4, 30, 2}},
                  {"2026-01-01T00", List{200, 10, 180, 1}},
                  {"2026-01-01T21", List{100, 20, 80, 1}}};
        auto d = Usage::report(hours, day, 0, 0);
        QCOMPARE(d["total"].toLongLong(), 330);
        QCOMPARE(d["cached"].toLongLong(), 260);
        QCOMPARE(d["bars"].toList().size(), 24);
        QCOMPARE(d["bars"].toList().at(21).toMap()["output"].toLongLong(), 20);
        QCOMPARE(Usage::report(hours, day, 1, 0)["total"].toLongLong(), 396);
        QCOMPARE(Usage::report(hours, day, 1, -1)["total"].toLongLong(), 100);
        QCOMPARE(Usage::report(hours, day, 2, 0)["total"].toLongLong(), 330);
        QCOMPARE(Usage::report(hours, day, 2, -1)["total"].toLongLong(), 166);
        QCOMPARE(Usage::report(hours, day.addDays(1), 0, 0)["total"].toLongLong(), 0);
        QCOMPARE(Usage::report(hours, day.addDays(4), 1, 0)["total"].toLongLong(), 0);
        QVERIFY(!Usage::report(hours, day, 2, -1)["older"].toBool());
    }
    void safeNames() {
        QVERIFY(safeRepo("SC117/Qwen4-35B-A3B-abliterated-UD-GGUF"));
        QVERIFY(!safeRepo("a/../b"));
        QVERIFY(!safe("/absolute"));
        QVERIFY(!safe("x/../../config"));
        QVERIFY(!safe("x/./b"));
        QTemporaryDir d;
#ifdef Q_OS_WIN
        QVERIFY(QDir(d.path()).mkdir("target"));
        QCOMPARE(QProcess::execute("cmd.exe", {"/d", "/c", "mklink", "/J",
                                               QDir::toNativeSeparators(d.filePath("link")),
                                               QDir::toNativeSeparators(d.filePath("target"))}), 0);
#else
        QVERIFY(QFile::link(d.path(), d.filePath("link")));
#endif
        QVERIFY(!under(d.path(), "link/anything.gguf"));
    }
    void split() {
        auto file = [](QString name) -> QVariant {
            return Map{{"rfilename", name}, {"size", 123}, {"lfs", Map{{"sha256", QString(64, 'c')}}}};
        };
        List files{file("UD-Q4_K_M/Qwen4-35B-A3B-abliterated-UD-Q4_K_M-00002-of-00002.gguf"),
                   file("mmproj-BF16.gguf"), file("../escape.gguf")};
        Map meta{{"id", "SC117/Qwen4-35B-A3B-abliterated-UD-GGUF"},
                 {"sha", QString(40, 'a')},
                 {"siblings", files}};
        QVERIFY(parse(meta).isEmpty());
        files << file("UD-Q4_K_M/Qwen4-35B-A3B-abliterated-UD-Q4_K_M-00001-of-00002.gguf");
        meta["siblings"] = files;
        auto v = parse(meta);
        QCOMPARE(v.size(), 1);
        auto m = v.first().toMap();
        QCOMPARE(m["quant"].toString(), "UD-Q4_K_M");
        QCOMPARE(m["files"].toList().size(), 3);
        QVERIFY(m["files"].toList()[0].toMap()["path"].toString().contains("00001-of-00002"));
        auto p = profile(m);
        QVERIFY(validProfile(p));
        p["port"] = 1;
        QVERIFY(!validProfile(p));
    }
};
QTEST_GUILESS_MAIN(Checks)
#include "core_tests.moc"

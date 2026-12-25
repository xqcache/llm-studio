#include "History.h"
#include "energy/Energy.h"
#include <QtSql>
#include <algorithm>
#include <functional>

namespace History {
namespace {
using DB = QSqlDatabase;
QSqlQuery sql(DB db, const QString &statement, const List &values = {}) {
    QSqlQuery q(db);
    if (!q.prepare(statement)) throw q.lastError().text();
    for (const auto &v : values) q.addBindValue(v);
    if (!q.exec()) throw q.lastError().text();
    return q;
}
QString json(const Map &m) {
    return QString::fromUtf8(QJsonDocument::fromVariant(m).toJson(QJsonDocument::Compact));
}
Map decode(const QVariant &v) {
    if (v.isNull()) return {};
    auto doc = QJsonDocument::fromJson(v.toByteArray());
    if (!doc.isObject()) throw QStringLiteral("Invalid history record");
    return doc.object().toVariantMap();
}
void schema(DB db) {
    sql(db,"PRAGMA journal_mode=WAL");
    sql(db,"PRAGMA foreign_keys=ON");
    sql(db,"PRAGMA secure_delete=ON");
    auto version = sql(db,"PRAGMA user_version");
    version.next();
    int v = version.value(0).toInt();
    version.finish();
    if (v > 1) throw QStringLiteral("History database requires a newer Studio");
    sql(db,"CREATE TABLE IF NOT EXISTS picture_records(kind TEXT, id TEXT, payload TEXT NOT NULL, PRIMARY KEY(kind,id))");
    if (v == 1) return;
    sql(db,"BEGIN IMMEDIATE");
    // The Splash collector can also create these first two tables before Studio starts.
    sql(db,"CREATE TABLE IF NOT EXISTS token_usage(engine TEXT,hour TEXT,input INTEGER,output INTEGER,cached INTEGER,requests INTEGER,revision INTEGER,PRIMARY KEY(engine,hour))");
    sql(db,"CREATE INDEX IF NOT EXISTS usage_changed ON token_usage(engine,revision)");
    sql(db,"CREATE TABLE IF NOT EXISTS usage_state(engine TEXT PRIMARY KEY,session TEXT,cursor TEXT,revision INTEGER)");
    sql(db,"CREATE TABLE IF NOT EXISTS inference_sessions(id TEXT PRIMARY KEY,engine TEXT,model TEXT,updated INTEGER,meta TEXT,revision INTEGER)");
    sql(db,"CREATE INDEX IF NOT EXISTS sessions_changed ON inference_sessions(engine,revision)");
    sql(db,"CREATE TABLE IF NOT EXISTS energy_daily(session TEXT REFERENCES inference_sessions(id),day TEXT,system_wh REAL,cpu_wh REAL,gpu_wh REAL,metrics TEXT,PRIMARY KEY(session,day))");
    sql(db,"CREATE TABLE IF NOT EXISTS power_samples(session TEXT REFERENCES inference_sessions(id),ms INTEGER,system_w REAL,inference_w REAL,gpu_device_w REAL,PRIMARY KEY(session,ms))");
    sql(db,"CREATE TABLE IF NOT EXISTS performance_samples(engine TEXT,model TEXT,ms INTEGER,decode REAL,prefill REAL,ttft_ms REAL,PRIMARY KEY(engine,model,ms))");
    sql(db,"CREATE TABLE IF NOT EXISTS cache_stats(engine TEXT,model TEXT,ms INTEGER,kv_bytes INTEGER,disk_bytes INTEGER,hit_rate REAL,reused INTEGER,writes_hour INTEGER,writes_day INTEGER,metrics TEXT,PRIMARY KEY(engine,model,ms))");
    sql(db,"CREATE TABLE IF NOT EXISTS chat_sessions(id TEXT PRIMARY KEY,engine TEXT,model TEXT,updated INTEGER,title TEXT)");
    sql(db,"CREATE INDEX IF NOT EXISTS chats_by_model ON chat_sessions(engine,model,updated)");
    sql(db,"CREATE TABLE IF NOT EXISTS chat_messages(id INTEGER PRIMARY KEY,session TEXT REFERENCES chat_sessions(id) ON DELETE CASCADE,role TEXT,content TEXT,image INTEGER)");
    sql(db,"CREATE INDEX IF NOT EXISTS messages_by_session ON chat_messages(session,id)");
    sql(db,"CREATE TABLE IF NOT EXISTS imports(source TEXT PRIMARY KEY)");
    sql(db,"PRAGMA user_version=1");
    sql(db,"COMMIT");
}

thread_local QString name, ready;
bool run(const std::function<void(DB)> &fn, bool write = true) {
    DB db;
    try {
        const auto file = path("data/studio.db");
        if (name.isEmpty()) name = QUuid::createUuid().toString();
        if (!DB::contains(name)) db = DB::addDatabase("QSQLITE",name);
        else db = DB::database(name,false);
        if (db.databaseName()!=file || !db.isOpen()) {
            ready.clear();
            db.close();
            if (!QDir().mkpath(path("data"))) throw QStringLiteral("Cannot create data directory");
            db.setDatabaseName(file);
            db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=1500");
            if (!db.open()) throw db.lastError().text();
#ifdef Q_OS_UNIX
            if (!QFile::setPermissions(file,QFile::ReadOwner|QFile::WriteOwner)) {
                db.close();
                throw QStringLiteral("Cannot secure history database");
            }
#endif
        }
        if (ready.isEmpty()) {
            schema(db);
            ready = file;
        }
        sql(db,write ? "BEGIN IMMEDIATE" : "BEGIN");
        fn(db);
        sql(db,"COMMIT");
        return true;
    } catch (const QString &error) {
        if (db.isOpen()) db.rollback();
        qWarning().noquote() << "Studio history:" << error;
        return false;
    }
}

void put(DB db, Map snapshot, bool legacy) {
    const auto id = snapshot.value("id").toString();
    const auto engine = snapshot.value("engine").toString();
    const auto days = snapshot.take("days").toMap();
    const auto ms = snapshot.value("timeMs");
    const auto live = snapshot.value("live").toMap();
    if (snapshot.value("version")!=1 || !id.startsWith(engine+"-") || snapshot.value("model").toString().isEmpty())
        throw QStringLiteral("Invalid energy session: ") + id;
    sql(db,"INSERT INTO inference_sessions VALUES(?,?,?,?,?,(SELECT coalesce(max(revision),0)+1 FROM inference_sessions WHERE engine=?)) "
           "ON CONFLICT(id) DO UPDATE SET updated=excluded.updated,meta=excluded.meta,revision=excluded.revision",
        {id,engine,snapshot.value("model"),ms,json(snapshot),engine});
    for (auto i=days.cbegin(); i!=days.cend(); ++i) {
        auto d=i.value().toMap();
        if (d.isEmpty() || !QDate::fromString(i.key(),Qt::ISODate).isValid())
            throw QStringLiteral("Invalid energy day: ") + i.key();
        sql(db,"INSERT INTO energy_daily VALUES(?,?,?,?,?,?) ON CONFLICT(session,day) DO UPDATE SET "
               "system_wh=excluded.system_wh,cpu_wh=excluded.cpu_wh,gpu_wh=excluded.gpu_wh,metrics=excluded.metrics "
               "WHERE metrics<>excluded.metrics",
            {id,i.key(),d.value("systemWh"),d.value("cpuWh"),d.value("gpuWh"),json(d)});
    }
    if (!legacy && !live.isEmpty() && ms.isValid())
        sql(db,"INSERT OR REPLACE INTO power_samples VALUES(?,?,?,?,?)",
            {id,ms,live.value("systemW"),live.value("watts"),live.value("systemGpuW")});
}
Map unpack(DB db, const QVariant &meta) {
    Map m=decode(meta), days;
    auto q=sql(db,"SELECT day,metrics FROM energy_daily WHERE session=?", {m.value("id")});
    while (q.next()) days[q.value(0).toString()]=decode(q.value(1));
    m["days"]=days;
    return m;
}
void importUsage(DB db, const QString &engine, const Map &m) {
    if (sql(db,"SELECT 1 FROM usage_state WHERE engine=?", {engine}).next()) return;
    if (!m.value("hours").canConvert<Map>() || m.value("version",1).toInt()!=1)
        throw QStringLiteral("Unknown token history format");
    auto hours=m.value("hours").toMap();
    for (auto i=hours.cbegin(); i!=hours.cend(); ++i) {
        auto key=i.key();
        if (key.size()!=13 || !QDate::fromString(key.left(10),Qt::ISODate).isValid() ||
            !QRegularExpression("^[T-]([01][0-9]|2[0-3])$").match(key.right(3)).hasMatch())
            throw QStringLiteral("Invalid hour");
        key[10]='T';
        auto row=i.value().toList();
        if (row.size()!=4) throw QStringLiteral("Invalid token counters");
        for (auto &value : row) {
            bool ok;
            auto n=value.toLongLong(&ok);
            if (!ok || n<0) throw QStringLiteral("Invalid token count");
            value=n;
        }
        sql(db,"INSERT INTO token_usage VALUES(?,?,?,?,?,?,1)",List{engine,key}+row);
    }
    sql(db,"INSERT INTO usage_state VALUES(?,?,?,1)",
        {engine,m.value("session"),json(m.value(engine=="splash"?"cursors":"cursor").toMap())});
}
// Import each file in its own transaction. Never mark a failed import as complete.
bool migrate(const QString &engine, bool usage) {
    static thread_local QHash<QString, QDateTime> checked;
    const auto key=home()+"/"+engine+(usage?"/usage":"/energy");
    const auto prefix=QString(usage?"run/usage/":"run/energy/");
    auto stamp=QFileInfo(path(prefix)).lastModified();
    if (checked.contains(key) && checked.value(key)==stamp) return true;
    auto files=QDir(path(prefix)).entryList({engine+(usage?".json":"-*.json")},QDir::Files|QDir::NoSymLinks);
    bool ok=true;
    for (auto &file : files) {
        const auto source=prefix+file;
        if (!run([&](DB db) {
            const bool imported = sql(db,"SELECT 1 FROM imports WHERE source=?", {source}).next();
            if (imported && usage) return;
            if (imported) {
                // Older helpers can keep replacing a JSON session after its first import.
                auto prior = sql(db,"SELECT updated FROM inference_sessions WHERE id=?", {file.chopped(5)});
                if (prior.next() && prior.value(0).toLongLong() >= QFileInfo(path(source)).lastModified().toMSecsSinceEpoch())
                    return;
            }
            auto m=read(source);
            if (usage) importUsage(db,engine,m);
            else {
                if (m.value("id")!=file.chopped(5) || m.value("engine")!=engine)
                    throw QStringLiteral("Invalid legacy session ")+file;
                auto prior = sql(db,"SELECT updated FROM inference_sessions WHERE id=?", {m.value("id")});
                if (!prior.next() || prior.value(0).toLongLong() < m.value("timeMs").toLongLong())
                    put(db,m,true);
            }
            sql(db,"INSERT OR IGNORE INTO imports VALUES(?)",{source});
        })) ok=false;
    }
    if (ok) checked.insert(key,stamp);
    return ok;
}
} // namespace

void closeForMove() {
    if (!name.isEmpty() && DB::contains(name)) DB::database(name,false).close();
    ready.clear();
}

// One independent, daily system series. Serialize with the background sampler
// and clip overlapping intervals during a handoff between app and supervisor.
bool machine(const QDateTime &at, std::optional<double> watts, QDateTime &previous, bool idle) {
    if (!watts || !qIsFinite(*watts) || *watts <= 0) {
        previous = {};
        return true;
    }
    auto start = std::exchange(previous,at);
    if (!start.isValid() || start >= at || start.msecsTo(at) > 10000) return true;
    return run([&](DB db) {
        const auto id = "machine-" + at.date().toString(Qt::ISODate);
        Map state{{"version",1},{"engine","machine"},{"model","machine"},{"id",id}};
        auto prior = sql(db,"SELECT updated,meta FROM inference_sessions WHERE id=?",{id});
        if (prior.next()) {
            const auto ms = prior.value(0).toLongLong();
            if (ms >= at.toMSecsSinceEpoch()) return;
            if (ms > start.toMSecsSinceEpoch()) start = at.addMSecs(ms-at.toMSecsSinceEpoch());
            state = unpack(db,prior.value(1));
        }
        prior.finish();
        if (idle) {
            const auto now = at.toMSecsSinceEpoch();
            auto samples = state.value("idleSystem").toList();
            while (!samples.isEmpty() && samples.first().toList().value(0).toLongLong() < now-60000)
                samples.removeFirst();
            samples.append(QVariant(List{now,*watts}));
            state["idleSystem"] = samples;
        }
        Energy::Meter sampler(state,{});
        sampler.add({start,0,{},{},{},{}});
        sampler.add({at,start.msecsTo(at)/1000.,{},{},{},watts});
        put(db,sampler.snapshot,false);
    });
}

// Freeze only pre-launch, service-off readings. A restarted helper reuses its session.
void lockBaseline(Map &state, qint64 startedMs) {
    if (state.contains("systemBaselineW")) return;
    QList<double> samples;
    const auto key = [](qint64 ms) {
        return "machine-" + QDateTime::fromMSecsSinceEpoch(ms).date().toString(Qt::ISODate);
    };
    if (!run([&](DB db) {
        auto q = sql(db,"SELECT meta FROM inference_sessions WHERE id IN (?,?)",
                     {key(startedMs-60000),key(startedMs)});
        while (q.next()) {
            const auto rows = decode(q.value(0)).value("idleSystem").toList();
            for (const auto &row : rows) {
                const auto pair = row.toList();
                const auto age = startedMs-pair.value(0).toLongLong();
                const double w = pair.value(1).toDouble();
                if (age > 0 && age <= 60000 && w > 0 && qIsFinite(w)) samples.append(w);
            }
        }
    },false) || samples.isEmpty()) return;
    std::sort(samples.begin(),samples.end());
    const auto n = samples.size();
    state["systemBaselineW"] = (samples[(n-1)/2]+samples[n/2])/2.;
}

// Before independent metering, only measured session intervals are available.
List legacySystemDays() {
    List rows;
    run([&](DB db) {
        auto q=sql(db,"SELECT day,metrics FROM energy_daily WHERE system_wh>0 AND session NOT LIKE 'machine-%'");
        while (q.next()) rows << Map{{"model","machine"},{"days",Map{{q.value(0).toString(),decode(q.value(1))}}}};
    },false);
    return rows;
}

bool save(const Map &snapshot) {
    return run([&](DB db){ put(db,snapshot,false); });
}
bool restore(const QString &id, Map &snapshot) {
    migrate(id.section('-',0,0),false);
    return run([&](DB db){
        auto q=sql(db,"SELECT meta FROM inference_sessions WHERE id=?", {id});
        if (q.next()) snapshot=unpack(db,q.value(0));
        else if (QFileInfo::exists(path("run/energy/"+id+".json"))) throw QStringLiteral("Unreadable session");
    },false);
}
bool changes(const QString &engine, qint64 &revision, List &sessions) {
    migrate(engine,false);
    auto last=revision;
    bool ok=run([&](DB db){
        auto q=sql(db,"SELECT revision,meta FROM inference_sessions WHERE engine=? AND revision>? ORDER BY revision",{engine,last});
        while (q.next()) {
            last=q.value(0).toLongLong();
            sessions.append(unpack(db,q.value(1)));
        }
    },false);
    if (ok) revision=last;
    return ok;
}
DailyTotals today() {
    DailyTotals totals;
    if (!QFileInfo::exists(path("data/studio.db"))) return totals;
    const QString day=QDate::currentDate().toString(Qt::ISODate);
    // Machine sessions already cover overlapping inference sessions.
    if (!run([&](DB db) {
        auto power=sql(db,"SELECT SUM(system_wh) FROM energy_daily WHERE day=? AND session LIKE 'machine-%'",{day});
        if (power.next() && !power.isNull(0)) totals.systemWh=power.value(0).toDouble();
        auto tokens=sql(db,"SELECT SUM(output) FROM token_usage WHERE hour>=? AND hour<?",{day+"T00",day+"T24"});
        if (tokens.next() && !tokens.isNull(0)) totals.outputTokens=tokens.value(0).toLongLong();
    },false)) return {};
    return totals;
}

bool usage(const QString &engine, Map &hours, qint64 &revision) {
    if (!migrate(engine,true)) return false;
    return run([&](DB db){
        auto s=sql(db,"SELECT revision FROM usage_state WHERE engine=?", {engine});
        auto next=s.next()?s.value(0).toLongLong():0;
        if (revision==next) return;
        const bool reload=revision<0 || next<revision;
        auto q=sql(db,"SELECT hour,input,output,cached,requests FROM token_usage WHERE engine=? AND revision>?",
                   {engine,reload ? -1 : revision});
        if (reload) hours.clear();
        while (q.next()) hours[q.value(0).toString()]=List{q.value(1),q.value(2),q.value(3),q.value(4)};
        if (q.lastError().isValid()) throw q.lastError().text();
        revision=next;
    },false);
}
bool count(const QString &engine, const QString &session, const Map &c, bool managed, const Map *instancePrior) {
    if (c.isEmpty() || session.isEmpty() || !migrate(engine,true)) return false;
    return run([&](DB db){
        auto q=sql(db,"SELECT session,cursor,revision FROM usage_state WHERE engine=?", {engine});
        bool first=!q.next() || q.value(0)!=session;
        auto prior=first?(managed?Map{}:c):decode(q.value(1));
        auto revision = q.isValid() ? q.value(2).toLongLong()+1 : 1;
        q.finish();
        // Concurrent workers own separate cursors. Never replace the legacy
        // service/log collector's cursor when incrementing the common totals.
        if (instancePrior) prior=*instancePrior;
        if ((instancePrior || !first) && prior==c) return;
        List values{engine,QDateTime::currentDateTime().toString("yyyy-MM-dd'T'HH")};
        for (const auto *key : {"prefill_input_tokens","decode_output_tokens","cached","requests"}) {
            auto n=c.value(key).toLongLong(), old=prior.value(key).toLongLong();
            values << (n<0?0:n<old?n:n-old);
        }
        values << revision;
        sql(db,"INSERT INTO token_usage VALUES(?,?,?,?,?,?,?) ON CONFLICT(engine,hour) DO UPDATE SET "
               "input=input+excluded.input,output=output+excluded.output,cached=cached+excluded.cached,requests=requests+excluded.requests,revision=excluded.revision",values);
        if (instancePrior) {
            sql(db,"INSERT INTO usage_state VALUES(?,?,?,1) ON CONFLICT(engine) DO UPDATE SET revision=revision+1",
                {engine,QStringLiteral(""),QStringLiteral("{}")});
            return;
        }
        sql(db,"INSERT INTO usage_state VALUES(?,?,?,1) ON CONFLICT(engine) DO UPDATE SET "
               "session=excluded.session,cursor=excluded.cursor,revision=revision+1",{engine,session,json(c)});
    });
}

void sample(const QString &engine, const QString &model, const Map &m) {
    if (engine.isEmpty() || model.isEmpty() || m.isEmpty()) return;
    const auto ms=QDateTime::currentMSecsSinceEpoch();
    static thread_local QHash<QString,qint64> last;
    const auto key=home()+"/"+engine+"/"+model;
    if (ms>=last.value(key) && ms-last.value(key)<5000) return;
    if (run([&](DB db){
        sql(db,"INSERT OR REPLACE INTO performance_samples VALUES(?,?,?,?,?,?)",
            {engine,model,ms,m.value("speed"),m.value("prefill"),m.value("ttft")});
        Map cache;
        for (const auto *k : {"kv","pages","disk","diskKv","diskState","limit","hitRate","reused","diskReused","hourWrites","writes"})
            if (m.value(k).isValid() && !m.value(k).isNull()) cache[k]=m.value(k);
        if (!cache.isEmpty())
            sql(db,"INSERT OR REPLACE INTO cache_stats VALUES(?,?,?,?,?,?,?,?,?,?)",
                {engine,model,ms,m.value("kv"),m.value("disk"),m.value("hitRate"),m.value("reused"),
                 m.value("hourWrites"),m.value("writes"),json(cache)});
    })) last[key]=ms;
}

bool append(const QString &engine, const QString &model, QString &id,
            const QString &prompt, const QString &answer, bool image) {
    const bool create = id.isEmpty();
    const auto target = create ? QUuid::createUuid().toString() : id;
    bool saved = false;
    const bool ok = run([&](DB db) {
        const auto now = QDateTime::currentMSecsSinceEpoch();
        if (create) {
            sql(db,"INSERT INTO chat_sessions VALUES(?,?,?,?,?)",
                {target,engine,model,now,prompt.simplified().left(36)});
        } else {
            // A reply arriving after deletion must never recreate the archive.
            auto update = sql(db,"UPDATE chat_sessions SET updated=max(updated+1,?) WHERE id=?",
                              {now,target});
            if (update.numRowsAffected() != 1) return;
        }
        sql(db,"INSERT INTO chat_messages(session,role,content,image) VALUES(?,'user',?,?),(?,'assistant',?,0)",
            {target,prompt,image,target,answer});
        saved = true;
    });
    if (!ok || !saved) return false;
    id = target;
    return true;
}
bool recentChats(List &out) {
    out.clear();
    if (!QFileInfo::exists(path("data/studio.db"))) return true;
    return run([&](DB db) {
        auto q = sql(db,"SELECT id,engine,model,updated,title FROM chat_sessions ORDER BY updated DESC LIMIT 100");
        while (q.next())
            out << Map{{"id",q.value(0)},{"engine",q.value(1)},{"model",q.value(2)},
                       {"updated",q.value(3)},{"title",q.value(4)}};
    },false);
}
List chats(const QString &engine, const QString &model) {
    List out;
    run([&](DB db) {
        auto q=sql(db,"SELECT id,updated,title FROM chat_sessions WHERE engine=? AND model=? ORDER BY updated DESC",{engine,model});
        while (q.next()) out << Map{{"id",q.value(0)},{"title",QDateTime::fromMSecsSinceEpoch(q.value(1).toLongLong())
            .toString("MM-dd HH:mm  ")+q.value(2).toString()}};
    },false);
    return out;
}
List messages(const QString &id) {
    List out;
    run([&](DB db) {
        auto q=sql(db,"SELECT role,content,image FROM chat_messages WHERE session=? ORDER BY id",{id});
        while (q.next()) out << Map{{"role",q.value(0)},{"content",q.value(1)},{"image",q.value(2)}};
    },false);
    return out;
}
static QMap<QString, qint64> chatSnapshot(DB db, const std::optional<QString> &id) {
    auto query = id ? sql(db, "SELECT id,updated FROM chat_sessions WHERE id=?", {*id})
                    : sql(db, "SELECT id,updated FROM chat_sessions");
    QMap<QString, qint64> sessions;
    while (query.next()) sessions.insert(query.value(0).toString(), query.value(1).toLongLong());
    if (query.lastError().isValid()) throw query.lastError().text();
    return sessions;
}

bool planChatRemoval(ChatRemoval &plan) {
    plan.sessions.clear();
    if (!QFileInfo::exists(path("data/studio.db"))) return true;
    return run([&](DB db) { plan.sessions = chatSnapshot(db, plan.id); }, false);
}

bool eraseChats(const ChatRemoval &plan, bool &changed) {
    changed = false;
    if (plan.sessions.isEmpty()) return true;
    // Never hold a SQLite writer lock while waiting for the user's confirmation.
    return run([&](DB db) {
        if (chatSnapshot(db, plan.id) != plan.sessions) {
            changed = true;
            return;
        }
        // Foreign keys cascade only to the messages of these sessions.
        if (plan.id) sql(db, "DELETE FROM chat_sessions WHERE id=?", {*plan.id});
        else sql(db, "DELETE FROM chat_sessions");
    });
}

bool erase(const QString &id) {
    return run([&](DB db){sql(db,"DELETE FROM chat_sessions WHERE id=?",{id});});
}
Map pictureRecord(const QString &kind, const QString &id) {
    Map result;
    run([&](DB db) {
        auto q=sql(db,"SELECT payload FROM picture_records WHERE kind=? AND id=?",{kind,id});
        if (q.next()) result=decode(q.value(0));
    },false);
    return result;
}
List pictures(const QString &kind) {
    List records;
    run([&](DB db) {
        auto q = sql(db,"SELECT payload FROM picture_records WHERE kind=? ORDER BY rowid DESC",{kind});
        while (q.next()) records << decode(q.value(0));
    },false);
    return records;
}
bool picture(const QString &kind, const QString &id, const Map &record) {
    return run([&](DB db) {
        if (record.isEmpty()) sql(db,"DELETE FROM picture_records WHERE kind=? AND id=?",{kind,id});
        else sql(db,"INSERT INTO picture_records VALUES(?,?,?) ON CONFLICT(kind,id) DO UPDATE SET payload=excluded.payload",{kind,id,json(record)});
    });
}
} // namespace History

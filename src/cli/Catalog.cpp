#include "Console.h"
#include "Client.h"
#include "daemon/Protocol.h"
#include "engine/Registry.h"
#include "models/Match.h"
#include <QtNetwork>
#ifdef Q_OS_WIN
#include <io.h>
#else
#include <unistd.h>
#endif

namespace Cli {
namespace {
QString take(QStringList &args, const QString &option) {
    const auto i = args.indexOf(option);
    if (i < 0) return {};
    args.removeAt(i);
    if (i >= args.size() || args[i].startsWith('-') || args[i].isEmpty()) fail(2,option+" requires a value");
    return args.takeAt(i);
}

QJsonDocument metadata(QUrl url, bool offline, bool direct) {
    const auto file = path("cache/metadata/cli-"+digest(url.toString())+".json");
    QFile cache(file);
    if (offline || (cache.exists() && QFileInfo(file).lastModified().secsTo(QDateTime::currentDateTime())<300)) {
        if (cache.open(QIODevice::ReadOnly)) {
            const auto doc = QJsonDocument::fromJson(cache.read(16*1024*1024));
            if (!doc.isNull()) return doc;
        }
        if (offline) fail(4,tr("No cached metadata","没有离线元数据"));
    }
    QNetworkAccessManager net;
    if (direct) net.setProxy(QNetworkProxy::NoProxy);
    QNetworkRequest req(url);
    req.setTransferTimeout(30000);
    req.setRawHeader("User-Agent","LLM-Studio");
    auto *reply = net.get(req);
    QEventLoop loop;
    QObject::connect(reply,&QNetworkReply::readyRead,&loop,[reply]{
        if (reply->bytesAvailable() > 16*1024*1024) reply->abort();
    });
    QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
    if (!reply->isFinished()) loop.exec();
    if (reply->error()) fail(1,reply->errorString());
    const auto bytes = reply->readAll();
    const auto doc = QJsonDocument::fromJson(bytes);
    if (doc.isNull()) fail(1,"Invalid repository response");
    QDir().mkpath(path("cache/metadata"));
    QSaveFile out(file);
    if (out.open(QIODevice::WriteOnly) && out.write(bytes)==bytes.size()) out.commit();
    return doc;
}

Map request(Map data) {
    data["op"]="download";
    auto result = Ipc::call(data);
    if (result.contains("error") && result.contains("code")) fail(result["code"].toInt(), result["error"].toString());
    return result;
}

void watch(const QString &id, bool quiet=false) {
    for (;;) {
        auto row = request({{"action","status"},{"id",id}});
        auto phase = row["phase"].toString();
        if (phase=="completed") { if (!quiet) print(row, id+" · "+phase); return; }
        if (phase=="失败") fail(1,row["error"].toString());
        if (phase=="已暂停") { if (quiet) fail(3,"Paused"); print(row,id+" · "+phase); return; }
        if (!json) {
            auto format = [](const QVariant &x){return QLocale().formattedDataSize(x.toLongLong());};
            send(stderr,("\r"+phase+"  "+format(row["done"])+" / "+format(row["total"])+"  "+format(row["speed"])+"/s    ").toUtf8());
        }
        QThread::msleep(500);
    }
}

} // namespace

void confirm(const QString &plan) {
#ifdef Q_OS_WIN
    bool tty = _isatty(_fileno(stdin));
#else
    bool tty = isatty(STDIN_FILENO);
#endif
    if (!tty || json) fail(5,tr("Confirm with --yes after --dry-run","请先 --dry-run 查看方案，再使用 --yes 确认"));
    send(stderr,(plan+tr("\nContinue? [y/N] ","\n确认继续？[y/N] ")).toUtf8());
    auto answer = QTextStream(stdin).readLine().trimmed().toLower();
    if (answer!="y" && answer!="yes") fail(5,tr("Canceled","已取消"));
}

struct Deployment {
    QString plan;
    Map model;
    bool installed = false, proxy = false;
    QString context;
};

static int executeCatalog(QStringList args, Deployment *deploy = nullptr) {
    const auto cmd = args.takeFirst();
    if (cmd=="downloads" || cmd=="download") {
        if (cmd=="downloads" && args.isEmpty()) {
            ensureDaemon();
            table(request({{"action","list"}})["items"].toList(),{"id","name","phase","done","total","speed"});
        } else if (cmd=="download" && args.size()==2 &&
                   QStringList{"status","pause","resume","cancel","retry"}.contains(args[0])) {
            ensureDaemon();
            auto result = request({{"action",args[0]},{"id",args[1]}});
            print(result,args[1]+" · "+result["phase"].toString());
        } else fail(2,"llms download status|pause|resume|cancel|retry ID");
        return 0;
    }
    const bool offline = args.removeAll("--offline")>0;
    const bool forceDirect = args.removeAll("--direct")>0;
    const bool proxy = args.removeAll("--proxy")>0;
    if (forceDirect && proxy) fail(2,"Choose --direct or --proxy");
    const bool direct = forceDirect || (!proxy && !modelProxy(readConfig("config/settings.json")));
    if (cmd=="search") {
        auto author = take(args,"--author");
        auto scale = take(args,"--size");
        if (args.size()!=1 || args[0].startsWith('-')) fail(2,"llms search TEXT [--author AUTHOR] [--size SCALE]");
        QUrl url(Registry::modelEndpoint+"api/models");
        QUrlQuery query;
        query.addQueryItem("search",args[0]);
        query.addQueryItem("filter","gguf");
        query.addQueryItem("limit","100");
        if (!author.isEmpty()) query.addQueryItem("author",author);
        url.setQuery(query);
        List rows;
        for (const auto &item : metadata(url,offline,direct).array()) {
            auto obj = item.toObject();
            auto repo = obj["id"].toString();
            if (!safeRepo(repo)) continue;
            auto size = parameterScale(repo);
            if (!scale.isEmpty() && scale.compare(size,Qt::CaseInsensitive)) continue;
            rows << Map{{"repo",repo},{"size",size},{"downloads",obj["downloads"].toInteger()}};
        }
        table(rows,{"repo","size","downloads"});
        return 0;
    }
    const bool pulling = cmd=="pull";
    const bool dry = pulling && args.removeAll("--dry-run");
    const bool yes = pulling && args.removeAll("--yes");
    const bool detached = pulling && args.removeAll("-d");
    auto quant = take(args,"--quant"), wanted = take(args,"--id");
    if (args.size()!=1 || !safeRepo(args[0])) fail(2,"Specify author/repository");
    if (offline && pulling && !dry) fail(5,"Offline mode forbids downloading");
    const auto repo = args.first();
    const auto obj = metadata(QUrl(Registry::modelEndpoint+"api/models/"+repo+"?blobs=true"),offline,direct).object();
    if (obj["id"].toString().compare(repo,Qt::CaseInsensitive)) fail(1,"Unexpected repository");
    List rows, filtered;
    QSet<QString> local;
    for (auto &v : models()) local.insert(idOf(v.toMap()));
    for (const auto &v : parse(obj.toVariantMap())) {
        auto m = v.toMap();
        if (!quant.isEmpty() && quant.compare(m["quant"].toString(),Qt::CaseInsensitive)) continue;
        if (!wanted.isEmpty() && wanted!=idOf(m)) continue;
        auto row = summary(m);
        row["installed"] = local.contains(idOf(m));
        row["weight"] = m["files"].toList().value(0).toMap()["path"];
        rows << row;
        filtered << m;
    }
    if (cmd=="versions") {
        table(rows,{"id","quant","editionLabel","bytes","installed","weight"});
        return 0;
    }
    if (filtered.isEmpty()) fail(4,tr("No complete, verifiable weights","没有匹配且可校验的完整权重"));
    if (!quant.isEmpty() && filtered.size()>1) fail(3,tr("Multiple editions. Use --id","同量化有多个版本，请指定 --id"));
    auto match = Match::language(Match::deviceFor({}),filtered);
    if (!match["ok"].toBool()) fail(3,match.value("reason").toString());
    auto selected = filtered[match["index"].toInt()].toMap();
    const auto id = idOf(selected);
    List files;
    qint64 total = 0;
    for (auto &part : selected["files"].toList())
        if (part.toMap()["role"]=="weight") files << part;
    if (match["vision"].toBool()) files << selected["projectors"].toList().at(match["projector"].toInt());
    QStringList lines{repo+" · "+match["label"].toString()+" · "+id,match["reason"].toString()};
    for (auto &v : files) {
        auto part=v.toMap();
        total += part["size"].toLongLong();
        lines << part["path"].toString();
    }
    selected["files"]=files;
    selected.remove("projectors");
    const bool useProxy = !direct;
    match["id"]=id;
    match["installed"]=local.contains(id);
    match["files"]=files;
    match["bytes"]=total;
    match["proxy"]=useProxy;
    match["source"]=Registry::modelEndpoint;
    lines << Registry::modelEndpoint+" · "+QLocale().formattedDataSize(total)+(useProxy?" · system proxy":" · direct");
    auto plan = lines.join('\n');
    if (deploy) {
        *deploy = {plan,selected,local.contains(id),useProxy,match["context"].toString()};
        return 0;
    }
    if (!pulling || dry || local.contains(id)) {
        if (local.contains(id)) plan += tr("\nAlready registered locally","\n已在本地登记");
        print(match,plan);
        return 0;
    }
    if (!yes) confirm(plan);
    ensureDaemon();
    auto result = request({{"action","pull"},{"model",selected},{"proxy",useProxy}});
    if (detached) print(result,id);
    else watch(id);
    return 0;
}

int catalog(QStringList args) { return executeCatalog(args); }

QString prepareRun(const QString &input, const QString &engine, QStringList options, int &context) {
    if (engine!="llama") fail(4,"No daemon adapter for requested engine");
    const bool offline = options.contains("--offline");
    const bool yes = options.removeAll("--yes");
    const bool pipe = options.removeAll("--non-interactive");
    const bool dry = options.removeAll("--dry-run");
    const bool direct = options.contains("--direct") ||
        (!options.contains("--proxy") && !modelProxy(readConfig("config/settings.json")));
    const bool file = QFileInfo(input).isFile();
    if (file && !input.endsWith(".gguf",Qt::CaseInsensitive)) fail(2,"Expected a GGUF file");
    if (!file && (input.endsWith(".gguf",Qt::CaseInsensitive) || QDir::isAbsolutePath(input) || input.startsWith('.')))
        fail(4,"Missing local file");
    QString model = input;
    QString query = input;
    if (!safeRepo(input)) query.replace(':','-');
    const int qi = options.indexOf("--quant");
    QStringList local;
    for (const auto &v : models()) {
        auto m = v.toMap();
        if (qi>=0 && m["quant"].toString().compare(options.value(qi+1),Qt::CaseInsensitive)) continue;
        if (QStringList{idOf(m),m["alias"].toString(),m["repo"].toString(),m["family"].toString(),
            m["repo"].toString().section('/',-1)}.contains(query,Qt::CaseInsensitive)) local << idOf(m);
    }
    Deployment deploy;
    if (!file && local.size()>1) fail(3,"Multiple local editions. Specify an ID from llms list");
    if (!file && !local.isEmpty()) model = local.first();
    if (!file && local.isEmpty()) {
        if (offline) fail(4,"No matching local model");
        if (!safeRepo(query)) {
            QUrl url(Registry::modelEndpoint+"api/models");
            QUrlQuery params;
            params.addQueryItem("search",query);
            params.addQueryItem("filter","gguf");
            params.addQueryItem("limit","10");
            url.setQuery(params);
            QStringList repos;
            for (auto item : metadata(url,false,direct).array()) {
                auto repo = item.toObject()["id"].toString();
                if (safeRepo(repo)) repos << repo;
            }
            if (repos.isEmpty()) fail(4,"No repository found");
            if (repos.size()>1) {
                if (json || yes || pipe) fail(3,"Specify a repository: "+repos.join(", "));
                for (int i=0;i<repos.size();++i)
                    send(stderr,(QString::number(i+1)+"  "+repos[i]+"\n").toUtf8());
                send(stderr,tr("Select repository number: ","选择仓库编号：").toUtf8());
                int index = QTextStream(stdin).readLine().trimmed().toInt()-1;
                if (index<0 || index>=repos.size()) fail(3,"Specify a repository");
                query = repos[index];
            } else query = repos.first();
        }
        executeCatalog(QStringList{"pull",query}+options,&deploy);
        model = idOf(deploy.model);
        if (context==0 && deploy.context.endsWith('K')) context=deploy.context.chopped(1).toInt()*1024;
    }
    if (!context) context=4096;
    auto program = path(Registry::find(engine)->directory()+"/llama-server");
#ifdef Q_OS_WIN
    program += ".exe";
#endif
    const bool install = !QFileInfo(program).isExecutable() && QStandardPaths::findExecutable("llama-server").isEmpty();
    const bool pull = !deploy.model.isEmpty() && !deploy.installed;
    auto plan = (deploy.plan.isEmpty() ? model : deploy.plan)+"\n"+engine+" · context "+QString::number(context)+"\n";
    if (dry) {
        const auto source = Registry::find(engine)->release;
        if (install) plan += tr("Requires engine installation: ","需要安装引擎：")+source;
        print({{"model",model},{"engine",engine},{"context",context},{"installEngine",install},
               {"engineSource",source},{"downloadModel",pull},{"files",deploy.model.value("files",List{})},
               {"revision",deploy.model.value("revision")},{"proxy",deploy.proxy}},plan.trimmed());
        return model;
    }
    if (install) {
        if (offline) fail(4,"No local engine in offline mode");
        auto args = QStringList{"install",engine};
        if (yes) args << "--yes";
        engines(args,plan,true);
    } else if (pull && !yes) confirm(plan);
    if (pull) {
        ensureDaemon();
        request({{"action","pull"},{"model",deploy.model},{"proxy",deploy.proxy}});
        watch(model,true);
    }
    return model;
}
}

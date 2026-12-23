#include "Routes.h"
#include "Client.h"
#include "ModelNames.h"
#include "DownloadProgress.h"
#include "daemon/Protocol.h"
#include "engine/Registry.h"
#include "models/Match.h"
#include <QtNetwork>
namespace Cli {
namespace {
QString take(QStringList &args, const QString &option) {
    const auto i = args.indexOf(option);
    if (i < 0) return {};
    args.removeAt(i);
    if (i >= args.size() || args[i].startsWith('-') || args[i].isEmpty()) fail(2,option+" requires a value");
    return args.takeAt(i);
}

QJsonDocument metadata(QUrl url, bool offline, const QString &route, bool refresh = false) {
    const auto file = path("cache/metadata/cli-"+digest(url.toString())+".json");
    QFile cache(file);
    if (offline || (!refresh && cache.exists() && QFileInfo(file).lastModified().secsTo(QDateTime::currentDateTime())<300)) {
        if (cache.open(QIODevice::ReadOnly)) {
            const auto doc = QJsonDocument::fromJson(cache.read(16*1024*1024));
            if (!doc.isNull()) return doc;
        }
        if (offline) fail(4,tr("No cached metadata","没有离线元数据"));
    }
    QNetworkAccessManager net;
    if (!DownloadRoute::apply(net,route)) fail(2,"Invalid proxy");
    QNetworkRequest req(url);
    req.setTransferTimeout(30000);
    req.setRawHeader("User-Agent","ModelIsle");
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
    if (data.value("action")=="update" && result.value("code")==4 && result.value("error")=="Download not found")
        fail(4,tr("Older daemon. When idle, run modelisle daemon restart.",
                  "后台进程版本较旧，请在空闲时运行 modelisle daemon restart。"));
    if (result.contains("error") && result.contains("code")) fail(result["code"].toInt(), result["error"].toString());
    return result;
}

QString addLocation(Map &row, const Map &model) {
    const auto location = modelLocation(model);
    if (location.isEmpty()) return {};
    row.insert(location);
    return tr("\nModel directory: ","\n模型目录：") + location.value("directory").toString()
         + tr("\nWeight file: ","\n权重文件：") + location.value("weightPath").toString();
}

void completed(Map row, bool quiet=false, const QString &revision={}) {
    // Look up the committed manifest, including for an older running daemon.
    const auto id = idOf(row);
    Map model;
    for (const auto &entry : models()) {
        if (idOf(entry.toMap())==id) {
            model = entry.toMap();
            break;
        }
    }
    if (!revision.isEmpty() && model.value("revision")!=revision)
        fail(3,tr("The requested revision was not installed.","未安装所请求的模型版本。"));
    const auto where = addLocation(row,model);
    if (where.isEmpty()) fail(4,tr("Installed weight file missing","未找到已登记的权重文件"));
    row["revision"] = model.value("revision");
    if (!quiet) print(row,id+tr(" · completed"," · 已完成")+where);
    else if (!json) send(stderr,(where.mid(1)+"\n").toUtf8());
}

void watch(const QString &id, bool quiet=false, const QString &revision={}) {
    DownloadProgress progress;
    QString lastPhase;
    for (;;) {
        auto row = request({{"action","status"},{"id",id}});
        auto phase = row["phase"].toString();
        if (phase != lastPhase) {
            progress.finish();
            lastPhase = phase;
            if (!json && phase=="校验中") send(stderr,tr("Verifying…\n","正在校验…\n").toUtf8());
            if (!json && phase=="安装中") send(stderr,tr("Installing…\n","正在安装…\n").toUtf8());
            if (!json && phase=="准备中") send(stderr,tr("Preparing download…\n","正在准备下载…\n").toUtf8());
        }
        if (phase=="completed") return completed(row,quiet,revision);
        if (phase=="失败") fail(1,row["error"].toString());
        if (phase=="已暂停") { if (quiet) fail(3,"Paused"); print(row,id+" · "+phase); return; }
        if (phase=="下载中")
            progress.update(row["done"].toLongLong(),row["total"].toLongLong(),row["speed"].toDouble());
        QThread::msleep(500);
    }
}

} // namespace

void confirm(const QString &plan) {
    if (!terminal() || json) fail(5,tr("Confirm with --yes after --dry-run","请先 --dry-run 查看方案，再使用 --yes 确认"));
    send(stderr,(plan+tr("\nContinue? [y/N] ","\n确认继续？[y/N] ")).toUtf8());
    auto answer = consoleInput().readLine().trimmed().toLower();
    if (answer!="y" && answer!="yes") fail(5,tr("Canceled","已取消"));
}

struct Deployment {
    QString plan;
    Map model;
    bool installed = false;
    QString route;
    QString context;
};

static int updateModel(QStringList args, bool apply, bool offline, const QString &route) {
    const bool dry = apply && args.removeAll("--dry-run");
    const bool yes = apply && args.removeAll("--yes");
    const bool detached = apply && args.removeAll("-d");
    const auto selector = takeSelector(args);
    if (!args.isEmpty()) fail(2,tr("Unexpected arguments","参数有误"));
    if (offline && apply && !dry) fail(5,tr("Offline mode forbids downloading","离线模式不能下载更新"));
    const auto local = ModelNames().resolve(models(),selector);
    const auto repo = local.value("repo").toString();
    const auto id = idOf(local);
    if (!safeRepo(repo) || local.value("managedExternally").toBool())
        fail(4,tr("No managed repository for this model","此模型没有可更新的受管仓库"));
    if (!offline && !json) send(stderr,tr("Checking for model updates…\n","正在检查模型更新…\n").toUtf8());
    const auto url = QUrl(Registry::modelEndpoint+"api/models/"+repo+"?blobs=true");
    const auto remote = metadata(url,offline,route,true).object();
    if (remote["id"].toString()!=repo) fail(1,tr("Unexpected repository","返回的仓库与本地登记不符"));
    const auto plan = modelUpdate(local,parse(remote.toVariantMap()));
    if (plan.isEmpty())
        fail(3,tr("No exact verifiable file set. Review 'modelisle versions' before choosing a version.",
                  "无法精确匹配已安装的分片和组件，请用 modelisle versions 重新核对版本。"));
    const auto updated = plan.value("model").toMap();
    const auto names = plan.value("names").toStringList();
    const auto bytes = plan.value("size").toLongLong();
    const auto revision = updated.value("revision").toString();
    Map result{{"id",id},{"repo",repo},{"current",local.value("revision")},{"revision",revision},
               {"available",!names.isEmpty()},{"changedFiles",names},{"bytes",bytes},{"route",route},
               {"offline",offline},{"dryRun",dry}};
    const auto where = addLocation(result,local);
    QStringList lines{id+" · "+repo+" · "+local.value("quant").toString()};
    if (offline) lines << tr("Using cached metadata","依据离线缓存检查");
    const auto previous = local.value("revision").toString();
    if (!names.isEmpty() && !previous.isEmpty() && previous!=revision)
        lines << previous.left(12) + " → " + revision.left(12);
    if (names.isEmpty()) lines << tr("Installed files are up to date.","已安装的文件没有变化。");
    else {
        lines << tr("%1 file(s) to update","有 %1 个文件可更新").arg(names.size())
                 +" · "+QLocale::c().formattedDataSize(bytes)+" · "+route;
        lines << names;
        if (!apply) lines << "modelisle model update "+id+(route=="direct" ? " --direct" : "");
    }
    const auto text = lines.join('\n') + where;
    if (!apply || dry || names.isEmpty()) {
        print(result,text);
        return 0;
    }
    if (!yes) confirm(text);
    ensureDaemon();
    Map selected{{"id",id},{"repo",repo},{"revision",revision},{"files",updated.value("files")}};
    auto queued = request({{"action","update"},{"id",id},{"model",selected},{"proxy",route},{"base",plan.value("base")}});
    if (detached) print(queued,id);
    else watch(id,false,revision);
    return 0;
}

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
            if (result["phase"]=="completed") completed(result);
            else print(result,args[1]+" · "+result["phase"].toString());
        } else fail(2,tr("Invalid or missing arguments.","参数有误或不完整。"));
        return 0;
    }
    const bool offline = args.removeAll("--offline")>0;
    const auto route = takeRoute(args,false);
    if (cmd=="check" || cmd=="update") return updateModel(args,cmd=="update",offline,route);
    if (cmd=="search") {
        auto author = take(args,"--author");
        auto scale = take(args,"--size");
        if (args.size()!=1 || args[0].startsWith('-')) fail(2,tr("Invalid or missing arguments.","参数有误或不完整。"));
        QUrl url(Registry::modelEndpoint+"api/models");
        QUrlQuery query;
        query.addQueryItem("search",args[0]);
        query.addQueryItem("filter","gguf");
        query.addQueryItem("limit","100");
        if (!author.isEmpty()) query.addQueryItem("author",author);
        url.setQuery(query);
        List rows;
        for (const auto &item : metadata(url,offline,route).array()) {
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
    const auto obj = metadata(QUrl(Registry::modelEndpoint+"api/models/"+repo+"?blobs=true"),offline,route).object();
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
    match["route"]=route;
    match["id"]=id;
    match["installed"]=local.contains(id);
    match["files"]=files;
    match["bytes"]=total;
    match["proxy"]=route!="direct";
    match["source"]=Registry::modelEndpoint;
    lines << Registry::modelEndpoint+" · "+QLocale().formattedDataSize(total)+" · "+route;
    auto plan = lines.join('\n');
    if (deploy) {
        *deploy = {plan,selected,local.contains(id),route,match["context"].toString()};
        return 0;
    }
    if (!pulling || dry || local.contains(id)) {
        if (local.contains(id)) {
            plan += tr("\nAlready registered locally","\n已在本地登记");
            plan += addLocation(match,ModelNames().resolve(models(),{id,false}));
            if (pulling) plan += "\nmodelisle model check " + id;
        }
        print(match,plan);
        return 0;
    }
    if (!yes) confirm(plan);
    ensureDaemon();
    auto result = request({{"action","pull"},{"model",selected},{"proxy",route}});
    if (detached) print(result,id);
    else watch(id);
    return 0;
}

int catalog(QStringList args) { return executeCatalog(args); }

QString prepareRun(const QString &input, const QString &engine, QStringList options, int &context, bool registered) {
    if (engine!="llama") fail(4,"No daemon adapter for requested engine");
    const bool offline = options.contains("--offline");
    const bool yes = options.removeAll("--yes");
    const bool pipe = options.removeAll("--non-interactive");
    const bool dry = options.removeAll("--dry-run");
    const auto toolRoute = takeRoute(options,true,"--tool-proxy");
    const auto route = takeRoute(options,false);
    options << "--proxy="+route;
    const bool file = !registered && QFileInfo(input).isFile();
    if (file && !input.endsWith(".gguf",Qt::CaseInsensitive)) fail(2,"Expected a GGUF file");
    if (!registered && !file && (input.endsWith(".gguf",Qt::CaseInsensitive) || QDir::isAbsolutePath(input) || input.startsWith('.')))
        fail(4,"Missing local file");
    QString model = input;
    QString query = input;
    if (!safeRepo(input)) query.replace(':','-');
    Deployment deploy;
    if (!file && !registered) {
        if (offline) fail(4,"No matching local model");
        if (!safeRepo(query)) {
            QUrl url(Registry::modelEndpoint+"api/models");
            QUrlQuery params;
            params.addQueryItem("search",query);
            params.addQueryItem("filter","gguf");
            params.addQueryItem("limit","10");
            url.setQuery(params);
            QStringList repos;
            for (auto item : metadata(url,false,route).array()) {
                auto repo = item.toObject()["id"].toString();
                if (safeRepo(repo)) repos << repo;
            }
            if (repos.isEmpty()) fail(4,"No repository found");
            if (repos.size()>1) {
                if (json || yes || pipe) fail(3,"Specify a repository: "+repos.join(", "));
                for (int i=0;i<repos.size();++i)
                    send(stderr,(QString::number(i+1)+"  "+repos[i]+"\n").toUtf8());
                send(stderr,tr("Select repository number: ","选择仓库编号：").toUtf8());
                int index = consoleInput().readLine().trimmed().toInt()-1;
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
               {"revision",deploy.model.value("revision")},{"proxy",route!="direct"},{"route",route},{"toolRoute",toolRoute}},plan.trimmed());
        return model;
    }
    if (install) {
        if (offline) fail(4,"No local engine in offline mode");
        auto args = QStringList{"install",engine,"--proxy="+toolRoute};
        if (yes) args << "--yes";
        engines(args,plan,true);
    } else if (pull && !yes) confirm(plan);
    if (pull) {
        ensureDaemon();
        request({{"action","pull"},{"model",deploy.model},{"proxy",deploy.route}});
        watch(model,true);
    }
    return model;
}
}

#include "Routes.h"
#include "Client.h"
#include "UpdateChecks.h"
#include "models/DraftFiles.h"
#include "models/DraftSources.h"
#include "ModelNames.h"
#include "DownloadProgress.h"
#include "daemon/Protocol.h"
#include "engine/Registry.h"
#include "engine/LaunchProfile.h"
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
    if (url.scheme()=="https" && !QSslSocket::supportsSsl())
        fail(1,tr("TLS unavailable. Restart ModelIsle and check the Qt TLS plugin.",
                  "TLS 不可用，请重新启动 ModelIsle 并检查 Qt TLS 插件。"));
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
    if ((data.value("action")=="update" || data.value("action")=="updateDraft") && result.value("code")==4 && result.value("error")=="Download not found")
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
    if (row.value("kind")=="draft") {
        const auto folder = DraftFiles::binding(model,row.value("engine","splash").toString());
        const auto draft = DraftFiles::manifest(folder);
        if (draft.isEmpty() || draft.value("revision")!=row.value("revision") ||
            (!revision.isEmpty() && draft.value("revision")!=revision))
            fail(3,tr("Draft revision was not linked","未关联所请求的 DFlash2 版本"));
        const auto dir = QDir::toNativeSeparators(path("models/"+folder));
        QStringList paths;
        for (const auto &part : DraftFiles::payload(draft)) {
            const auto file = QDir::toNativeSeparators(path("models/"+folder+"/"+part));
            if (!QFileInfo(file).isFile()) fail(4,tr("Missing draft file","DFlash2 文件缺失"));
            paths << file;
        }
        row["directory"] = dir;
        row["filePaths"] = paths;
        row["repo"] = draft.value("repo");
        print(row,id+tr(" · DFlash2 linked"," · DFlash2 已关联")+"\n"+dir);
        return;
    }
    if (!revision.isEmpty() && model.value("revision")!=revision)
        fail(3,tr("The requested revision was not installed.","未安装所请求的模型版本。"));
    const auto where = addLocation(row,model);
    if (where.isEmpty()) fail(4,tr("Installed weight file missing","未找到已登记的权重文件"));
    row["revision"] = model.value("revision");
    if (!quiet) print(row,id+tr(" · completed"," · 已完成")+where);
    else if (!json) send(stderr,(where.mid(1)+"\n").toUtf8());
}

void watch(const QString &id, bool quiet=false, const QString &revision={}, bool draft=false) {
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
        if (phase=="completed") {
            if (draft && row.value("kind")!="draft") fail(3,tr("Draft operation interrupted","DFlash2 更新中断"));
            return completed(row,quiet,revision);
        }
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

static Map checkedModelPlan(const Map &local, const List &variants) {
    const auto plan = modelUpdate(local,variants);
    if (plan.isEmpty())
        fail(3,tr("Cannot match the exact file set. Review 'modelisle versions'.",
                  "无法精确匹配分片和组件，请用 modelisle versions 核对。"));
    return plan;
}

static List draftPackages(const List &models, bool includeUnlinked, const QString &engine) {
    QMap<QString,QStringList> links;
    for (const auto &entry : models) {
        const auto model = entry.toMap();
        const auto refs=DraftFiles::bindings(model);
        for (auto it=refs.begin();it!=refs.end();++it)
            if (engine.isEmpty() || engine==it.key()) links[it.value().toString()] << idOf(model);
    }
    if (includeUnlinked && under(home(),"models/"+DraftFiles::prefix.chopped(1))) {
        const QDir dir(path("models/"+DraftFiles::prefix));
        for (const auto &name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
            const auto folder = DraftFiles::prefix + name;
            if (!DraftFiles::validFolder(folder)) continue;
            if (!links.contains(folder) && (dir.exists(name+"/studio-draft.json") || dir.exists(name+"/model.safetensors")))
                links.insert(folder,{});
        }
    }
    List packages;
    for (auto it=links.cbegin(); it!=links.cend(); ++it) {
        const auto folder = it.key();
        auto local = under(home(),"models/"+folder) ? DraftFiles::manifest(folder) : Map{};
        if (!engine.isEmpty() && local.value("engine","splash")!=engine) continue;
        local["folder"] = folder;
        local["linkedModels"] = it.value();
        // Only the local manifest can identify the source of a shared package.
        local["id"] = folder.section('/',-1);
        packages << local;
    }
    return packages;
}

static int checkModels(QStringList args, bool offline, const QString &route) {
    const bool all = args.removeOne("--all");
    const bool draftsOnly = args.removeOne("--draft");
    const auto engine=draftsOnly ? take(args,"--engine") : QString();
    if (!engine.isEmpty() && DraftFiles::format(engine).isEmpty()) fail(2,"Unsupported draft engine");
    if (!all && !draftsOnly) fail(2,tr("Expected --all or --draft","请指定 --all 或 --draft"));
    if (all && !args.isEmpty()) fail(2,tr("Use --all without a model ID or alias","--all 不能与其他模型参数同时使用"));
    auto selection = models();
    if (!all) {
        const auto selector = takeSelector(args);
        if (!args.isEmpty()) fail(2,tr("Unexpected arguments","参数有误"));
        selection = {ModelNames().resolve(selection,selector)};
    }
    const auto drafts = draftPackages(selection,all,engine);
    if (!all && drafts.isEmpty()) fail(4,tr("No draft linked to this model","此模型未关联草稿组件"));
    const auto weights = draftsOnly ? List{} : selection;
    const auto entries = weights + drafts;
    // Group by repository so that quantizations and shared components reuse one
    // fresh response. Release the potentially large file listing after each group.
    QMap<QString,QList<int>> groups;
    List rows;
    for (int i=0; i<entries.size(); ++i) {
        const auto local = entries.at(i).toMap();
        const bool draft = i>=weights.size();
        const auto repo = local.value("repo").toString();
        Map row{{"id",idOf(local)},{"kind",draft ? "draft" : "model"},{"repo",repo},
                {"current",local.value("revision")},{"offline",offline},{"route",route}};
        if (draft) {
            row["linkedModels"] = local.value("linkedModels");
            row["engine"]=local.value("engine","splash");
            row["file"]=local.value("sourceFile","model.safetensors");
            row["folder"] = local.value("folder");
        } else row["quant"] = local.value("quant");
        if (!safeRepo(repo) || local.value("managedExternally").toBool())
            row["reason"] = draft ? tr("Missing draft manifest","缺少组件来源清单")
                                  : tr("No managed repository","无受管仓库");
        else groups[repo] << i;
        rows << row;
    }
    if (offline && !json) send(stderr,tr("Using cached metadata\n","依据离线缓存检查\n").toUtf8());
    int checked = 0;
    for (auto it=groups.cbegin(); it!=groups.cend(); ++it) {
        const auto repo = it.key();
        if (!json && !offline)
            send(stderr,QString("[%1/%2] %3\n").arg(++checked).arg(groups.size()).arg(repo).toUtf8());
        Map remote;
        QString error;
        try {
            remote = metadata(QUrl(Registry::modelEndpoint+"api/models/"+repo+"?blobs=true"),offline,route,true).object().toVariantMap();
            if (remote.value("id")!=repo || !DraftFiles::hexHash(remote.value("sha").toString(),40))
                fail(1,tr("Invalid repository metadata","仓库元数据无效"));
        } catch (const Failure &e) { error = e.message; }
        const auto variants = it.value().first()<weights.size() ? parse(remote) : List{};
        for (int i : it.value()) {
            auto row = rows.at(i).toMap();
            const auto local = entries.at(i).toMap();
            if (!error.isEmpty()) row["error"] = error;
            else try {
                row["revision"] = remote.value("sha");
                if (i>=weights.size()) {
                    const auto change = DraftFiles::changes(local,DraftFiles::corresponding(local,remote));
                    if (change.isEmpty()) fail(3,tr("Incomplete draft metadata","组件清单不完整"));
                    row.insert(change);
                } else {
                    const auto plan = checkedModelPlan(local,variants);
                    row["changedFiles"] = plan.value("names");
                    row["available"] = !plan.value("names").toStringList().isEmpty();
                    row["bytes"] = plan.value("size");
                }
            } catch (const Failure &e) { row["reason"] = e.message; }
            rows[i] = row;
        }
    }
    const int status = reportChecks(rows);
    if (!json && !all && rows.first().toMap().value("available").toBool()) {
        const auto next = "modelisle update "+idOf(selection.first().toMap())+" --draft --engine "+rows.first().toMap().value("engine").toString()+
                          (route=="direct" ? " --direct" : "");
        send(stderr,(next+"\n").toUtf8());
    }
    return status;
}

static int updateDraft(const Map &model, QString engine, const QString &route, bool offline, bool dry, bool yes, bool detached) {
    const auto id = idOf(model);
    const auto refs=DraftFiles::bindings(model);
    if (engine.isEmpty() && refs.size()>1) fail(3,tr("Specify --engine","请指定 --engine"));
    if (engine.isEmpty() && !refs.isEmpty()) engine=refs.firstKey();
    const auto folder=DraftFiles::binding(model,engine);
    if (folder.isEmpty()) fail(4,tr("No linked draft","此模型未关联 DFlash2"));
    const auto local = DraftFiles::manifest(folder);
    const auto repo = local.value("repo").toString();
    if (!safeRepo(repo) || !DraftFiles::hexHash(local.value("revision").toString(),40) || model.value("managedExternally").toBool())
        fail(4,tr("No managed draft source","没有可验证的 DFlash2 来源，已保留原关联"));
    if (!offline && !json) send(stderr,tr("Checking DFlash2…\n","正在检查 DFlash2…\n").toUtf8());
    const auto url = QUrl(Registry::modelEndpoint+"api/models/"+repo+"?blobs=true");
    const auto remote = metadata(url,offline,route,true).object().toVariantMap();
    Map choice;
    if (engine!="splash") {
        if (remote.value("id")!=repo || local.value("engine")!=engine) fail(3,"Unexpected draft repository");
        choice={{"engine",engine},{"file",local.value("sourceFile")}};
    }
    auto result = DraftFiles::updatePlan(model,remote,choice);
    if (result.isEmpty()) fail(3,tr("Cannot verify draft metadata","无法核实 DFlash2 文件清单，已保留原关联"));
    const auto target = result.take("target").toMap();
    const auto base = result.take("base").toString();
    const auto revision = target.value("revision").toString();
    result.insert(Map{{"id",id},{"kind","draft"},{"engine",engine},{"file",target.value("sourceFile","model.safetensors")},{"repo",repo},{"revision",revision},
                      {"route",route},{"offline",offline},{"dryRun",dry}});
    QStringList lines{id+" · DFlash2 · "+repo};
    if (offline) lines << tr("Using cached metadata","依据离线缓存检查");
    const bool changed = result.value("available").toBool();
    if (!changed) lines << tr("Draft files are up to date.","DFlash2 已是最新版本。");
    else {
        lines << result.value("current").toString().left(12)+" → "+revision.left(12)
              << result.value("changedFiles").toStringList();
        if (result.value("reuse").toBool()) lines << tr("Verify and reuse local copy","校验并复用已安装版本");
        else lines << tr("Download ","需下载 ")+QLocale::c().formattedDataSize(result.value("bytes").toLongLong())+" · "+route;
        lines << tr("Only this model will switch. Keep the old draft.","只切换该模型的关联，保留原组件。");
    }
    const auto text = lines.join('\n');
    if (dry || !changed) {
        print(result,text);
        return 0;
    }
    if (!yes) confirm(text);
    ensureDaemon();
    const auto job = request({{"action","updateDraft"},{"model",Map{{"id",id}}},{"id",id},
                              {"choice",choice},{"metadata",DraftFiles::metadata(target)},{"base",base},{"proxy",route}});
    if (detached) print(job,id+" · DFlash2");
    else watch(id,false,revision,true);
    return 0;
}

static int updateModel(QStringList args, bool apply, bool offline, const QString &route) {
    const bool draft = apply && args.removeOne("--draft");
    const auto engine=draft ? take(args,"--engine") : QString();
    const bool dry = apply && args.removeAll("--dry-run");
    const bool yes = apply && args.removeAll("--yes");
    const bool detached = apply && args.removeAll("-d");
    const auto selector = takeSelector(args);
    if (!args.isEmpty()) fail(2,tr("Unexpected arguments","参数有误"));
    if (offline && apply && !dry) fail(5,tr("Offline mode forbids downloading","离线模式不能下载更新"));
    const auto local = ModelNames().resolve(models(),selector);
    if (draft) return updateDraft(local,engine,route,offline,dry,yes,detached);
    const auto repo = local.value("repo").toString();
    const auto id = idOf(local);
    if (!safeRepo(repo) || local.value("managedExternally").toBool())
        fail(4,tr("No managed repository for this model","此模型没有可更新的受管仓库"));
    if (!offline && !json) send(stderr,tr("Checking for model updates…\n","正在检查模型更新…\n").toUtf8());
    const auto url = QUrl(Registry::modelEndpoint+"api/models/"+repo+"?blobs=true");
    const auto remote = metadata(url,offline,route,true).object();
    if (remote["id"].toString()!=repo) fail(1,tr("Unexpected repository","返回的仓库与本地登记不符"));
    const auto plan = checkedModelPlan(local,parse(remote.toVariantMap()));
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
        if (!apply) lines << "modelisle update "+id+(route=="direct" ? " --direct" : "");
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

static List searchCatalog(const QString &text,const QString &author,const QString &scale,
                          bool offline,const QString &route,bool images=false) {
    QUrl url(Registry::modelEndpoint+"api/models");
    QUrlQuery query;
    query.addQueryItem("search",text);
    query.addQueryItem("filter",images?"text-to-image":"gguf");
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
    return rows;
}

Map tuiCatalog(const QString &query,bool versions,const QString &route,bool images) {
    const bool offline=qEnvironmentVariableIntValue("HF_HUB_OFFLINE")==1;
    if (!versions) return {{"items",searchCatalog(query,{},{},offline,route,images)}};
    if (!safeRepo(query)) fail(2,"Specify author/repository");
    auto obj=metadata(QUrl(Registry::modelEndpoint+"api/models/"+query+"?blobs=true"),offline,route).object();
    if (obj["id"].toString().compare(query,Qt::CaseInsensitive)) fail(1,"Unexpected repository");
    if (images) return {{"repo",obj["id"].toString()},{"revision",obj["sha"].toString()}};
    auto rows=parse(obj.toVariantMap());
    if (rows.isEmpty()) fail(4,tr("No verifiable weights","未找到可校验的完整权重"));
    auto device=Match::deviceFor();
    auto best=Match::language(device,rows);
    return {{"items",rows},{"index",best.value("ok").toBool()?best.value("index").toInt():-1}};
}

static int draftCommand(QStringList args,bool offline,const QString &route) {
    if (args.isEmpty()) fail(2,"Expected draft search or draft link");
    const auto action=args.takeFirst();
    const bool link=action=="link";
    if (!link && action!="search") fail(2,"Expected draft search or draft link");
    auto engine=take(args,"--engine");
    if (engine.isEmpty()) {
        engine=settings().value("defaultEngine").toString();
        if (!Registry::find(engine) || DraftFiles::format(engine).isEmpty())
            engine=DraftFiles::engines().value(0).toMap().value("id").toString();
    }
    const auto query=take(args,link?"--repo":"--query");
    const auto file=link?take(args,"--file"):QString();
    const auto quant=link?take(args,"--quant"):QString();
    const bool yes=link && args.removeOne("--yes"), dry=link && args.removeOne("--dry-run");
    const bool detached=link && args.removeOne("-d");
    const auto selector=takeSelector(args);
    if (!args.isEmpty() || (link && !query.contains('/'))) fail(2,"Expected --repo AUTHOR/REPO");
    const auto model=ModelNames().resolve(models(),selector);
    const auto result=DraftSources::search(model,engine,query,route,offline);
    if (result.contains("error")) fail(2,result.value("error").toString());
    List rows;
    for (const auto &v:result.value("items").toList()) {
        auto row=v.toMap();
        if ((!file.isEmpty() && file!=row.value("file")) ||
            (!quant.isEmpty() && quant.compare(row.value("quant").toString(),Qt::CaseInsensitive))) continue;
        if (!link) {
            for (auto k:{"metadata","base","choice"}) row.remove(k);
            row["size"]=QLocale::c().formattedDataSize(row.value("bytes").toLongLong());
        }
        rows<<row;
    }
    if (!link) {
        if (result.value("partial").toBool() && !json)
            send(stderr,tr("Partial results. Specify a repository to narrow the search.\n","结果不完整，可指定完整仓库名。\n").toUtf8());
        if (rows.isEmpty() && !json && !result.value("otherFormats").toStringList().isEmpty())
            send(stderr,(engine+tr(" requires "," 需要 ")+DraftFiles::format(engine)+
                         tr(". Found: ","，找到的格式为 ")+result.value("otherFormats").toStringList().join(", ")+"\n").toUtf8());
        if (json) {
            auto output=result;
            output["items"]=rows;
            print(output,QString());
        }
        else table(rows,{"repo","engine","file","quant","size","status","compatibility"});
        return 0;
    }
    if (rows.isEmpty()) fail(4,tr("No verifiable draft","未找到可校验的草稿文件"));
    if (rows.size()!=1) fail(3,tr("Ambiguous draft. Specify --file.","多个候选，请用 --file 指定具体文件"));
    auto row=rows.first().toMap();
    const auto plan=DraftSources::review(model,row);
    if (plan.isEmpty()) fail(3,"Draft changed");
    const auto id=idOf(model);
    Map req{{"action","updateDraft"},{"model",Map{{"id",id}}},{"id",id},{"metadata",row.take("metadata")},
            {"choice",row.take("choice")},{"base",row.take("base")},{"proxy",route}};
    row["id"]=id;
    row["dryRun"]=dry;
    row["route"]=route;
    const auto text=id+" · "+engine+" · "+row["repo"].toString()+" / "+row["file"].toString()+"\n"+
        tr("Previously linked: ","原关联：")+row["previous"].toString()+"\n"+
        tr("Confirm compatibility. Keep old files.","请确认兼容性，原文件会保留。")+" "+
        QLocale::c().formattedDataSize(row["downloadBytes"].toLongLong())+" · "+route;
    if (dry || !plan.value("available").toBool()) {print(row,text);return 0;}
    if (offline && !plan.value("reuse").toBool()) fail(5,"Offline mode forbids downloading");
    if (!yes) confirm(text);
    ensureDaemon();
    const auto job=request(req);
    if (detached) print(job,id+" · DFlash2");
    else watch(id,false,row["revision"].toString(),true);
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
    if (cmd=="draft") return draftCommand(args,offline,route);
    if (cmd=="check" && (args.contains("--all") || args.contains("--draft")))
        return checkModels(args,offline,route);
    if (cmd=="check" || cmd=="update") return updateModel(args,cmd=="update",offline,route);
    if (cmd=="search") {
        auto author = take(args,"--author");
        auto scale = take(args,"--size");
        if (args.size()!=1 || args[0].startsWith('-')) fail(2,tr("Invalid or missing arguments.","参数有误或不完整。"));
        auto rows=searchCatalog(args[0],author,scale,offline,route);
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
            if (pulling) plan += "\nmodelisle check " + id;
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
    if (!Registry::find(engine) || !Registry::find(engine)->background) fail(4,"No daemon adapter for requested engine");
    const bool offline = options.contains("--offline");
    const bool yes = options.removeAll("--yes");
    const bool pipe = options.removeAll("--non-interactive");
    const bool dry = options.removeAll("--dry-run");
    const auto toolRoute = takeRoute(options,true,"--tool-proxy");
    const auto route = takeRoute(options,false);
    options << "--proxy="+route;
    const bool file = !registered && QFileInfo(input).isFile();
    if (file && engine=="splash") fail(2,"Splash requires a registered model");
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
    if (!context) context=LaunchProfile::context(LaunchProfile::saved(engine,model));
    const bool install = !LaunchProfile::installed(engine);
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

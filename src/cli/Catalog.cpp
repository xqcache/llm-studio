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

void watch(const QString &id) {
    for (;;) {
        auto row = request({{"action","status"},{"id",id}});
        auto phase = row["phase"].toString();
        if (phase=="completed") { print(row, id+" · "+phase); return; }
        if (phase=="失败") fail(1,row["error"].toString());
        if (phase=="已暂停") { print(row,id+" · "+phase); return; }
        if (!json) {
            auto format = [](const QVariant &x){return QLocale().formattedDataSize(x.toLongLong());};
            send(stderr,("\r"+phase+"  "+format(row["done"])+" / "+format(row["total"])+"  "+format(row["speed"])+"/s    ").toUtf8());
        }
        QThread::msleep(500);
    }
}

void confirm(const QString &plan) {
#ifdef Q_OS_WIN
    bool tty = _isatty(_fileno(stdin));
#else
    bool tty = isatty(STDIN_FILENO);
#endif
    if (!tty || json) fail(5,tr("Confirm with --yes after --dry-run","请先 --dry-run 查看方案，再使用 --yes 确认"));
    send(stderr,(plan+tr("\nDownload? [y/N] ","\n确认下载？[y/N] ")).toUtf8());
    auto answer = QTextStream(stdin).readLine().trimmed().toLower();
    if (answer!="y" && answer!="yes") fail(5,tr("Canceled","已取消"));
}
}

int catalog(QStringList args) {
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
    const bool direct = args.removeAll("--direct")>0;
    const bool proxy = args.removeAll("--proxy")>0;
    if (direct && proxy) fail(2,"Choose --direct or --proxy");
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
    const bool useProxy = proxy || (!direct && settings().value("modelDownloadProxy",true).toBool());
    match["id"]=id;
    match["installed"]=local.contains(id);
    match["files"]=files;
    match["bytes"]=total;
    match["proxy"]=useProxy;
    match["source"]=Registry::modelEndpoint;
    lines << Registry::modelEndpoint+" · "+QLocale().formattedDataSize(total)+(useProxy?" · system proxy":" · direct");
    auto plan = lines.join('\n');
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
}

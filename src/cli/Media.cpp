#include "Client.h"
#include "Console.h"
#include "ModelNames.h"
#include "daemon/Ocr.h"
#include "core/History.h"
#include <csignal>
#ifdef STUDIO_PDF
#include <QPdfDocument>
#include <QImage>
#endif

namespace Cli {
namespace {
volatile std::sig_atomic_t interrupted=0;
void cancel(int) { interrupted=1; }

Map checked(Map response) {
    if (response.contains("error")) fail(response.value("code",1).toInt(),response["error"].toString());
    return response;
}
QString take(QStringList &args,const QString &flag,QString fallback={}) {
    const auto index=args.indexOf(flag);
    if (index<0) return fallback;
    args.removeAt(index);
    if (index==args.size() || args[index].isEmpty() || args[index].startsWith("--") || args.count(flag))
        fail(2,flag+" requires one value");
    return args.takeAt(index);
}
QString outputFile(QStringList &args) {
    auto file=take(args,"--output");
    if (file.isEmpty()) return {};
    const QFileInfo dest(file);
    if (dest.exists() || dest.isSymLink() || !dest.dir().exists())
        fail(2,tr("Specify a new file in an existing directory","请指定现有目录下的新文件"));
    return dest.absoluteFilePath();
}
void saveNew(const QString &path,const QByteArray &data) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly|QIODevice::NewOnly)) fail(1,file.errorString());
    if (file.write(data)!=data.size() || !file.flush()) {
        file.remove();
        fail(1,"Cannot save "+path);
    }
}
Map imageCall(QString action,Map request={}) {
    request["op"]="image";
    request["action"]=action;
    auto response=Ipc::call(request);
    // Successful jobs outlive the daemon's in-memory queue.
    if (action=="status" && response.value("code").toInt()==4) {
        const auto key=idOf(request);
        if (!QUuid(key).isNull() && QUuid(key).toString(QUuid::WithoutBraces)==key) {
            const auto record=History::pictureRecord("image",key);
            const auto file=path("outputs/images/"+key+".png");
            if (!record.isEmpty() && QFileInfo(file).isFile()) {
                Map result{{"state","completed"},{"id",key},{"path",file},
                           {"name",record.value("model").toMap().value("name")}};
                for (const auto *field : {"width","height","seed","seconds","resultWidth","resultHeight","profile","wh"})
                    if (record.contains(field)) result[field]=record[field];
                return result;
            }
        }
    }
    return checked(response);
}
Map profile(const Map &config,const QString &selector) {
    const auto key=selector.isEmpty()?config.value("selected").toString():selector;
    Map selected;
    for (const auto &v : config.value("profiles").toList()) {
        auto p=v.toMap();
        if (key.isEmpty() || (idOf(p)!=key && p.value("name")!=key)) continue;
        if (!selected.isEmpty()) fail(3,"Ambiguous image profile, use an ID");
        selected=p;
    }
    if (selected.isEmpty()) fail(4,tr("Select a profile from 'modelisle image list'","请从 modelisle image list 选择生图配置"));
    return selected;
}
void image(QStringList args) {
    const auto verb=args.takeFirst();
    if (verb=="list" && args.isEmpty()) {
        auto config=readConfig("config/pictures.json");
        List rows;
        for (const auto &v : config.value("profiles").toList()) {
            auto p=v.toMap();
            rows << Map{{"id",idOf(p)},{"name",p["name"]},{"engine",p["engine"]},{"kind",p["kind"]},
                        {"selected",idOf(p)==config["selected"]}};
        }
        return table(rows,{"id","name","engine","kind","selected"});
    }
    if (verb=="generate") {
        const auto out=outputFile(args);
        const bool detached=args.removeAll("-d")>0;
        if (detached && !out.isEmpty()) fail(2,"--output requires foreground generation");
        const auto selector=take(args,"--model");
        const auto size=take(args,"--size","1024x1024").toLower().split('x');
        if (size.size()!=2) fail(2,"Expected WIDTHxHEIGHT");
        Map job{{"width",size.first().toInt()},{"height",size.last().toInt()}};
        for (QString key : {"steps","seed","cfg","strength","scale"}) {
            const auto value=take(args,"--"+key);
            if (value.isEmpty()) continue;
            bool ok=false;
            if (key=="steps" || key=="seed") job[key]=value.toInt(&ok);
            else job[key]=value.toDouble(&ok);
            if (!ok || !qIsFinite(job[key].toDouble())) fail(2,"Invalid --"+key);
        }
        for (QString key : {"init","lora"}) {
            const auto file=take(args,"--"+key);
            if (file.isEmpty()) continue;
            if (!QFileInfo(file).isFile()) fail(4,"File not found: "+file);
            job[key]=QFileInfo(file).absoluteFilePath();
        }
        job["negative"]=take(args,"--negative");
        if (args.size()!=1 || args[0].startsWith('-') || args[0].trimmed().isEmpty()) fail(2,"Expected a prompt");
        job["prompt"]=args[0];
        job["profile"]=idOf(profile(readConfig("config/pictures.json"),selector));
        ensureDaemon();
        const auto result=imageCall("submit",{{"job",job}});
        const auto id=result.value("ids").toList().value(0).toString();
        if (id.isEmpty()) fail(1,"Missing job ID");
        if (detached) return print({{"id",id}},id);
        if (!json) send(stderr,("image "+id+"\n").toUtf8());
        QString last;
        for (;;) {
            if (interrupted) {
                Ipc::call({{"op","image"},{"action","cancel"},{"id",id}});
                fail(130,"Cancelled");
            }
            auto row=imageCall("status",{{"id",id}});
            const auto state=row.value("state").toString();
            if (state=="completed") {
                auto file=row.value("path").toString();
                if (!out.isEmpty()) {
                    if (!QFile::copy(file,out)) fail(1,"PNG saved in gallery, copy failed: "+file);
                    row["output"]=out;
                    file=out;
                }
                return print(row,file);
            }
            if (state!="running" && state!="queued") fail(state=="cancelled"?130:1,row.value("reason").toString());
            if (last!=state) { if (!json) send(stderr,state.toUtf8()+"\n"); last=state; }
            QThread::msleep(350);
        }
    }
    if (verb=="jobs" && args.isEmpty()) {
        auto report=Ipc::call({{"op","image"},{"action","jobs"}});
        if (report.value("error")!="Daemon unavailable") checked(report);
        return table(report.value("items").toList(),{"id","name","state","width","height","seed"});
    }
    Map req;
    if (verb=="start") {
        req["port"]=take(args,"--port","8091").toInt();
        if (args.isEmpty()) ensureDaemon();
    } else if (verb=="cancel" || verb=="promote" || verb=="status") {
        if (args.size()!=1) fail(2,"Expected an image job ID");
        req["id"]=args.takeFirst();
    } else if (verb!="stop" && verb!="release") fail(2,"Unknown image command");
    if (!args.isEmpty()) fail(2,"Unexpected arguments");
    const auto result=imageCall(verb,req);
    QString text=result.value("state",verb).toString();
    for (auto key : {"id","path","reason"}) if (result.contains(key)) text+="  "+result[key].toString();
    if (result.value("listening").toBool()) text+="  http://127.0.0.1:"+result.value("port").toString()+"/v1/images/generations";
    print(result,text);
}

Map vision(QString instance,QString model,QString engine,bool allowOverBudget) {
    if (!model.isEmpty()) {
        const auto local=ModelNames().resolve(models(),{model,false});
        ensureDaemon();
        const auto row=launchInstance({{"op","start"},{"engine",engine},{"modelId",idOf(local)},
                                       {"temporary",true},{"requireVision",true}},allowOverBudget);
        instance=idOf(row);
    }
    QDeadlineTimer timeout(180000);
    do {
        Map match;
        const auto report=Ipc::call({{"op","observe"}});
        if (report.value("code").toInt()!=4) checked(report);
        for (const auto &v : report.value("instances").toList()) {
            const auto row=v.toMap();
            if (!row.value("vision").toBool() || (!instance.isEmpty() && idOf(row)!=instance)) continue;
            if (row.value("state")!="ready" && !(row.value("state")=="starting" && !instance.isEmpty())) continue;
            if (!match.isEmpty()) fail(3,tr("Multiple vision instances, specify --instance ID","多个视觉实例可用，请指定 --instance ID"));
            match=row;
        }
        if (match.isEmpty()) fail(4,tr("No ready vision instance. Use --model with a local vision model.",
                                        "没有可用的视觉实例，请用 --model 指定本地视觉模型。"));
        if (match["state"]=="ready") return match;
        if (interrupted) fail(130,"Cancelled");
        QThread::msleep(300);
    } while (!timeout.hasExpired());
    fail(1,"Vision model startup timed out");
}
QString recognize(const Map &row,const QString &prompt,const QByteArray &image) {
    if (image.isEmpty() || image.size()>Ocr::maxImage) fail(2,"Expected a nonempty page up to 16 MiB");
    Ocr::Reply reply(row,prompt,image);
    QEventLoop loop;
    QTimer timer;
    QObject::connect(&timer,&QTimer::timeout,&reply,[&]{ if (interrupted) reply.abort(); });
    timer.start(100);
    QObject::connect(&reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
    loop.exec();
    if (interrupted) fail(130,"Cancelled");
    if (reply.error()) fail(1,reply.errorString());
    const auto obj=QJsonDocument::fromJson(reply.readAll()).object();
    auto choice=obj["choices"].toArray().at(0).toObject();
    if (choice["finish_reason"]=="length") fail(1,"Truncated OCR response. Increase the reply limit.");
    const auto text=Ocr::content(choice);
    if (text.isEmpty()) fail(1,"Empty OCR result");
    return text;
}
void ocr(QStringList args) {
    const auto instance=take(args,"--instance"),model=take(args,"--model");
    const bool allowOverBudget=args.removeAll("--allow-over-budget")>0;
    if (allowOverBudget && model.isEmpty()) fail(2,"--allow-over-budget requires --model");
    if ((!instance.isEmpty() && !model.isEmpty()) || (model.isEmpty() && args.contains("--engine")))
        fail(2,"Use --instance ID or --model MODEL [--engine ID]");
    const auto engine=take(args,"--engine","llama"),out=outputFile(args);
    const auto prompt=take(args,"--prompt","Extract this page as Markdown in reading order. Preserve the original language, tables and code. Return only the recognized content.");
    const auto page=take(args,"--page");
    if (args.size()!=1 || args[0].startsWith('-') || prompt.size()>8000) fail(2,"Expected a local image or PDF");
    const QFileInfo file(args.first());
    if (!file.isFile()) fail(4,"Input file not found");
    QStringList results;
    if (file.suffix().compare("pdf",Qt::CaseInsensitive)==0) {
#ifdef STUDIO_PDF
        QPdfDocument doc;
        if (doc.load(file.absoluteFilePath())!=QPdfDocument::Error::None || doc.pageCount()<1)
            fail(2,"Cannot open PDF");
        const int first=page.isEmpty()?1:page.toInt(),last=page.isEmpty()?doc.pageCount():first;
        if (first<1 || last>doc.pageCount()) fail(2,"Invalid PDF page");
        const auto worker=vision(instance,model,engine,allowOverBudget);
        for (int n=first;n<=last;++n) {
            if (interrupted) fail(130,"Cancelled");
            if (!json) send(stderr,QString("%1/%2\n").arg(n).arg(doc.pageCount()).toUtf8());
            const auto points=doc.pagePointSize(n-1);
            if (points.isEmpty()) fail(1,"Invalid page size");
            auto size=(points*qMin(200./72,4600./qMax(points.width(),points.height()))).toSize();
            QBuffer buf;
            buf.open(QIODevice::WriteOnly);
            if (!doc.render(n-1,size).save(&buf,"JPEG",90)) fail(1,"Cannot render PDF page");
            results << recognize(worker,prompt,buf.data());
        }
#else
        fail(4,"PDF input requires a build with Qt PDF");
#endif
    } else {
        if (!page.isEmpty()) fail(2,"--page requires PDF");
        QFile source(file.absoluteFilePath());
        if (!source.open(QIODevice::ReadOnly) || file.size()>Ocr::maxImage) fail(2,"Cannot open image or image exceeds 16 MiB");
        auto bytes=source.read(Ocr::maxImage+1);
        if (!bytes.startsWith("\xff\xd8\xff") && !bytes.startsWith("\x89PNG\r\n\x1a\n")) fail(2,"Expected PNG or JPEG");
        results << recognize(vision(instance,model,engine,allowOverBudget),prompt,bytes);
    }
    const auto text=results.join("\n\n");
    Map result{{"text",text},{"pages",results.size()}};
    if (!out.isEmpty()) {
        saveNew(out,text.toUtf8()+"\n");
        result["path"]=out;
    }
    print(result,out.isEmpty()?text:out);
}
}
int media(QStringList args) {
    std::signal(SIGINT,cancel);
    std::signal(SIGTERM,cancel);
    if (args.takeFirst()=="ocr") ocr(args);
    else image(args);
    return 0;
}
}

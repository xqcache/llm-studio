#include "ImageQueue.h"
#include "Protocol.h"
#include "energy/Power.h"

using namespace Data;
using Ipc::error;
namespace {
Map summary(const Map &job, const char *state) {
    const auto m=job.value("model").toMap();
    Map row{{"state",state},{"name",m.value("name")},{"model",Map{{"name",m.value("name")}}},
            {"prompt",job.value("prompt").toString().left(96)}};
    for (const auto *key : {"id","profile","width","height","seed","steps","cfg","queuedAt","seconds","resultWidth","resultHeight","wh"})
        if (job.contains(key)) row[key]=job[key];
    return row;
}
}

void ImageQueue::create() {
    pictures=std::make_unique<Pictures>(this);
    auto *p=pictures.get();
    connect(p,&Pictures::message,this,[this](QString text){problem=text;});
    auto unlock=[this,p]{
        if (p->transfers.isEmpty() && p->installation.isEmpty()) writer.reset();
    };
    connect(p,&Pictures::transfersChanged,this,unlock);
    connect(p,&Pictures::catalogChanged,this,unlock);
    connect(p,&Pictures::dependenciesReady,this,[this,p](int revision,List parts){
        if (!waiting || revision!=p->dependencyRevision) return;
        for (auto v : parts) {
            auto part=v.toMap();
            if (part.contains("local")) continue;
            if (!part.contains("entry")) planError=part.value("title").toString()+" "+part.value("error").toString();
            else plan<<part.value("entry");
        }
        waiting=false;
    });
    connect(p,&Pictures::completed,this,&ImageQueue::complete);
    connect(&p->sample,&QTimer::timeout,this,[this] {
        Map live;
        if (const auto watts=Energy::machineWatts()) live["systemW"]=*watts;
        setProperty("energy",Map{{"live",live}});
    });
}

void ImageQueue::complete(Map job,const QString &failure) {
    const auto key=idOf(job);
    const auto file=references.take(key);
    if (!file.isEmpty() && !references.values().contains(file)) QFile::remove(file);
    const bool cancel=failure=="已取消";
    auto result=summary(job,failure.isEmpty() ? "completed" : cancel ? "cancelled" : "failed");
    if (failure.isEmpty()) {
        latest=key;
        result["path"]=path("outputs/images/"+key+".png");
    } else {
        result["reason"]=failure.left(300);
        if (!cancel) failed=key;
    }
    recent.prepend(result);
    if (recent.size()>128) recent.removeLast();
}

Map ImageQueue::snapshot() const {
    List rows;
    if (!pictures) return {{"items",rows}};
    const auto &p=*pictures;
    for (const auto &v : p.jobs)
        rows << summary(v.toMap(),rows.isEmpty() && p.generating() ? "running" : "queued");
    return {{"items",rows},{"loaded",p.loaded()},{"listening",p.listening()},{"active",p.generating()},
            {"port",p.api.serverPort()},{"progress",p.progress},{"status",p.status},{"clock",p.queueTime()},
            {"latest",latest},{"failed",failed}};
}

Map ImageQueue::command(const Map &req) {
    const auto action=req.value("action").toString();
    if (action=="watch" || action=="jobs") {
        auto state=snapshot();
        if (action=="watch" && req.value("recent").toBool()) {
            List rows;
            for (const auto &r : recent) {
                rows<<r;
                if (rows.size()>=20) break;
            }
            state["recent"]=rows;
        }
        if (pictures && req.value("transfers").toBool()) {
            List downloads;
            for (auto *t : pictures->transfers) {
                auto row=t->status();
                row["imageTransfer"]=true;
                downloads<<row;
            }
            state["transfers"]=downloads;
            state["installation"]=pictures->installation;
            state["notice"]=problem;
        }
        return state;
    }
    if (!pictures) create();
    auto &p=*pictures;
    if (action!="toolStatus") problem.clear();
    const auto key=idOf(req);
    if (req.value("catalog").toBool()) return catalog(req);
    if (action=="status" || action=="promote" || action=="cancel") {
        for (int i=0;i<p.jobs.size();++i) {
            const auto job=p.jobs[i].toMap();
            if (idOf(job)!=key) continue;
            if (action=="status") return summary(job,i==0 && p.generating()?"running":"queued");
            if (action=="cancel") p.cancel(i);
            else p.promote(i);
            return {{"id",key},{"action",action}};
        }
        if (action=="status")
            for (const auto &r : recent) if (idOf(r)==key) return r;
        return error(4,"Image task not found");
    }
    if (action=="release") {
        if (!p.jobs.isEmpty()) return error(3,"Image generation in progress");
        p.release();
        return {{"loaded",p.loaded()}};
    }
    p.settings=read("config/pictures.json");
    p.profiles=p.settings.take("profiles").toList();
    if (action=="reload") {
        p.idle.stop();
        const int minutes=p.settings.value("idle",5).toInt();
        if (p.loaded() && p.jobs.isEmpty() && minutes>=0) p.idle.start(minutes*60000);
        return {};
    }
    if (action=="start" || action=="stop") {
        const bool start=action=="start";
        if (start && p.listening()) return error(3,"Image API already running");
        p.listen(start,req.value("port",8091).toInt(),req.value("lan").toBool(),req.value("key").toString());
        if (p.listening()!=start) return error(3,problem);
        return {{"listening",p.listening()},{"port",p.api.serverPort()}};
    }
    if (action!="submit") return error(2,"Unknown image action");
    // IDs, result paths, model paths and client socket ownership are server-controlled.
    const auto input=req.value("job").toMap();
    Map job;
    for (const auto *key : {"profile","prompt","negative","init","lora","scale","strength",
                            "width","height","steps","cfg","seed"})
        if (input.contains(key)) job[key]=input[key];
    const auto model=p.profile(job.value("profile").toString());
    if (model.isEmpty()) return error(4,"Image profile not found");
    if (!job.contains("steps")) job["steps"]=model.value("steps",25);
    if (!job.contains("cfg")) job["cfg"]=model.value("cfg",4);
    const auto count=req.value("count",1).toInt();
    QString copy;
    const auto source=job.value("init").toString();
    if (!source.isEmpty()) {
        const auto from=p.resolve(source);
        const QFileInfo input(from);
        if (!p.references.isValid() || !input.isFile() || input.size()>64*1024*1024)
            return error(2,"Invalid reference image (max 64 MiB)");
        copy=p.references.filePath(Pictures::id()+"."+input.suffix());
        if (!QFile::copy(from,copy)) return error(1,"Cannot stage reference image");
        job["init"]=copy;
    }
    if (!p.submit(job,count)) {
        if (!copy.isEmpty()) QFile::remove(copy);
        return error(2,problem.isEmpty()?QString("Image request rejected"):problem);
    }
    if (!copy.isEmpty()) {
        for (const auto &v : p.jobs)
            if (v.toMap().value("init")==copy) references[idOf(v.toMap())]=copy;
        if (!references.values().contains(copy)) QFile::remove(copy);
    }
    return {{"ids",p.submittedIds}};
}

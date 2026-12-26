#include "Client.h"
#include "ModelNames.h"
#include "models/DraftSources.h"
#include "Terminal.h"
#include "daemon/Start.h"
#include "daemon/LaunchMemory.h"
#include "engine/LaunchProfile.h"
#include <QtConcurrent>
#include <QSslSocket>
#include "TuiCanvas.h"
#include "TuiMetrics.h"
#include "core/History.h"
#include "core/EnglishMessages.h"
#include "engine/Tools.h"
#include <array>
#include <algorithm>

namespace Cli {
namespace {
using namespace Tui;
bool isEnter(int key) { return key=='\r' || key=='\n'; }

enum Page { Models, Instances, Downloads, Images, Discover, Engines, Sessions, Settings, Overview, Pages };
const QStringList sections{"models","instances","downloads","images"};
struct Snapshot {
    std::array<List,Pages> rows;
    Resources resources;
    List tools;
    QVariant watts;
    History::DailyTotals today;
    Map images;
    bool modelSystem=false;
    QStringList engines;
    QString error,logId;
    QStringList logs;
    int pid=0, gateway=0, api=0;
};

QString sizeText(qint64 n) { return QLocale::c().formattedDataSize(n,1); }
QString percent(const Map &row) {
    double total=row.value("total").toDouble();
    return total>0 ? QString::number(int(100*qBound(0.,row.value("done").toDouble()/total,1.)))+"%" : "-";
}
QString phase(const Map &row) {
    const auto p=row.value("phase").toString();
    static const QMap<QString,QString> codes{{"已暂停","paused"},{"准备中","preparing"},{"失败","failed"},
        {"下载中","downloading"},{"校验中","verifying"},{"安装中","installing"}};
    return codes.value(p,p);
}

Snapshot observe(QString logId={},int page=-1) {
    Snapshot s;
    try {
        const ModelNames names;
        for (const auto &v : models()) {
            auto m=v.toMap();
            auto row=localSummary(m,names);
            if (page>=0) {
                for (const auto &file : m.value("files").toList())
                    if (file.toMap().value("role")=="vision") row["vision"]=true;
                row["parts"]=m.value("files").toList().size();
            }
            s.rows[Models]<<row;
        }
        if (page>=0) s.resources=Resources::read(Match::deviceFor().ram,page==Overview);
        if (page==Overview) s.today=History::today();
        if (page==Engines || page==Models) {
            Tools tools;
            for (const auto &entry : tools.engines()) {
                auto m=entry.toMap();
                m.remove("task");
                s.tools<<m;
                if (page==Engines) s.rows[Engines]<<m;
            }
        }
        if (page==Sessions && !History::recentChats(s.rows[Sessions]))
            s.error=tr("Cannot read conversations","读取会话失败");
        for (const auto &tool : Registry::tools)
            if (tool.background && LaunchProfile::installed(tool.id)) s.engines<<tool.id;
        const auto settings=readConfig("config/settings.json");
        s.modelSystem=modelProxy(settings);
        auto preferred=s.engines.indexOf(settings.value("defaultEngine").toString());
        if (preferred>0) s.engines.move(preferred,0);

        const auto report=Ipc::call({{"op","observe"}});
        if (report.value("code")==4) {
            // Do not launch the daemon or resume a transfer just to display it.
            for (const auto &v : readConfig("config/downloads.json").value("pending").toList()) {
                const auto item=v.toMap();
                const auto model=item.value("model").toMap();
                s.rows[Downloads]<<Map{{"id",item.value("key")},{"phase","已暂停"},
                    {"quant",model.value("quant")},{"name",model.value("repo",model.value("id",item.value("key")))}};
            }
            return s;
        }
        if (report.contains("error")) { s.error=report.value("error").toString(); return s; }
        s.watts=report.value("systemWatts");
        s.pid=report.value("pid").toInt();
        s.gateway=report.value("gateway").toMap().value("port").toInt();
        s.rows[Instances]=report.value("instances").toList();
        if (!logId.isEmpty()) {
            s.logId=logId;
            try { s.logs=instanceLog(logId).split('\n',Qt::SkipEmptyParts); }
            catch (const Failure &e) { s.logs<<e.message; }
        }
        const auto downloads=Ipc::call({{"op","watchDownloads"}});
        s.rows[Downloads]=downloads.value("items").toList();
        s.error=downloads.value("error").toString();
        const auto images=Ipc::call({{"op","image"},{"action","watch"},{"recent",page==Images},{"transfers",page>=0}});
        s.rows[Images]=images.value("items").toList();
        s.images=images;
        s.rows[Downloads]+=images.value("transfers").toList();
        if (page==Engines && !images.contains("error")) {
            auto extra=Ipc::call({{"op","image"},{"action","toolStatus"},{"catalog",true}});
            s.rows[Engines]+=extra.value("items").toList();
        }
        if (page==Engines || page==Downloads) {
            auto progress=images.value("installation").toString();
            if (!progress.isEmpty()) s.error=progress;
        }
        s.rows[Images]+=images.value("recent").toList();
        s.api=images.value("port").toInt();
        if (images.contains("error") && images.value("code")!=4) s.error=images.value("error").toString();
    } catch (const Failure &e) { s.error=e.message; }
    return s;
}

void snapshot(const Snapshot &s) {
    if (!s.error.isEmpty()) fail(1,s.error);
    List rows{Map{{"section","daemon"},{"name","modelisled"},{"state",s.pid?"running":"stopped"},
                  {"id",s.pid?QString::number(s.pid):QString()}}};
    for (int i=0;i<sections.size();++i) for (const auto &item : s.rows[i]) {
        const auto m=item.toMap();
        Map row{{"section",sections[i]},{"id",idOf(m)},{"name",m.value("name",m.value("model"))},
                {"state",m.value("state")}};
        if (i==Models) {
            row["state"]="local";
            row["detail"]=m.value("quant");
            row["alias"]=m.value("cliAlias");
        } else if (i==Instances) {
            row["detail"]=m.value("engine").toString()+"  "+m.value("port").toString();
        } else if (i==Downloads) {
            row["state"]=phase(m);
            row["detail"]=percent(m);
        } else row["detail"]=m.value("width").toString()+"x"+m.value("height").toString();
        rows<<row;
    }
    table(rows,{"section","name","state","detail","id"});
}

QString stateText(QString code) {
    if (!chinese) return code;
    static const QMap<QString,QString> labels{{"completed","已完成"},{"cancelled","已取消"},{"ready","就绪"},{"starting","启动中"},{"failed","失败"},
        {"stopping","停止中"},{"unauthorized","认证失败"},{"running","生成中"},{"queued","排队中"},
        {"paused","已暂停"},{"preparing","准备中"},{"downloading","下载中"},{"verifying","校验中"},{"installing","安装中"}};
    return labels.value(code,code);
}


QString str(const Map &m,const char *key,QString fallback="—") {
    auto value=m.value(key).toString();
    return value.isEmpty()?fallback:value;
}
QString num(double n) {return n>=0?QString::number(n,'f',1):"—";}
QString bytes(const Map &m,const char *key) {
    return m.value(key).toLongLong()>0?sizeText(m.value(key).toLongLong()):"—";
}
QString routeName(bool system) {return system?tr("System proxy","系统代理"):tr("Direct","直连");}
QString resolution(const Map &m) {
    return str(m,"resultWidth",str(m,"width"))+" × "+str(m,"resultHeight",str(m,"height"));
}
QString stamp(const Map &m) {
    return QDateTime::fromMSecsSinceEpoch(m.value("updated").toLongLong()).toString("MM-dd HH:mm");
}
QString identity(const Map &m) {return m.value("id",m.value("repo")).toString();}

Map act(const Map &request) {
    try {
        auto op=request.value("op").toString();
        auto route=str(request,"proxy");
        if (op=="draftSearch") {
            for (const auto &entry:models()) {
                const auto m=entry.toMap();
                if (idOf(m)==idOf(request))
                    return DraftSources::search(m,str(request,"engine"),request.value("query").toString(),route);
            }
            return {{"error","Unknown model"}};
        }
        if (op=="search" || op=="versions") {
            bool image=request.value("images").toBool();
            auto result=tuiCatalog(str(request,"query"),op=="versions",route,image);
            if (!image || op=="search") return result;
            auto ready=Ipc::ensure(true);
            if (ready.contains("error")) return ready;
            result.insert(Map{{"op","image"},{"action","versions"},{"catalog",true}});
            return Ipc::call(result);
        }
        if (op=="image" && request.value("action")=="plan") {
            auto plan=Ipc::call(request);
            if (plan.contains("error")) return plan;
            QDeadlineTimer deadline(120000);
            while (!deadline.hasExpired()) {
                auto result=Ipc::call({{"op","image"},{"action","review"},{"id",idOf(plan)},{"catalog",true}});
                if (!result.value("waiting").toBool()) return result;
                QThread::msleep(250);
            }
            fail(1,tr("Dependency check timed out","组件核对超时"));
        }
        if (op=="tools") {
            Map updates;
            QStringList problems;
            auto ready=Ipc::ensure(true);
            if (!ready.contains("error"))
                Ipc::call({{"op","image"},{"action","checkTools"},{"catalog",true},{"proxy",route}});
            for (const auto &tool : Registry::tools) {
                try { updates[tool.id]=tuiEngine("check",tool.id,route,{}); }
                catch (const Failure &e) {problems<<tool.id+" "+e.message;}
            }
            return {{"updates",updates},{"notice",problems.join(" · ")}};
        }
        if (op=="tool") return tuiEngine(str(request,"action"),str(request,"id"),route,request);
        if (op=="start" || op=="download") {
            auto ready=Ipc::ensure(true);
            if (ready.contains("error")) return ready;
            // Refresh at confirmation too, including when an older daemon is still serving.
            if (op=="start") for (const auto &v : ready.value("instances").toList()) {
                const auto job=v.toMap();
                if (job.value("modelId")==request.value("modelId") && job.value("state")!="failed")
                    return job;
            }
        }
        return Ipc::call(request);
    } catch (const Failure &e) { return {{"code",e.code},{"error",e.message}}; }
}

struct Dashboard {
    EnglishMessages messages;
    QString ui(const QString &source) const {
        return chinese ? source : messages.status(source);
    }
    Snapshot data;
    Terminal screen;
    int page=Models,span=0,filter=0,scroll=0;
    std::array<int,Pages> cursor{};
    QString engine,notice,question,logId,focus,memory;
    Map pending,submitted,latest;
    bool help=false,loading=true,busy=false,dirty=true,fetching=false;
    QFuture<Map> action;
    QFuture<Snapshot> refresh;
    QElapsedTimer timer;
    const Match::Device device=Match::deviceFor();
    QList<Sample> history;
    double cpu=-1;
    Map prefs=readConfig("config/tui.json");
    History::ChatRemoval removal;
    QString term,input,session,answer;
    Map chat;
    QJsonArray transcript;
    bool imageSearch=false;
    bool searching=false,streaming=false,quit=false;
    List variants,preview;
    QString previewKey;
    int variant=0,recommend=-1;
    QString language=Language::mode(readConfig("config/settings.json").value("language").toString());
    QStringList filters() const { return {tr("All","全部"),"INFO","WARN","HTTP"}; }
    QStringList intervals() const { return {tr("1 min","1 分钟"),tr("5 min","5 分钟"),tr("1 h","1 小时")}; }
    const int minutes[3]={1,5,60};
    bool simple() const {return prefs.value("ascii").toBool();}
    bool light() const {return prefs.value("light").toBool();}
    bool toolSystem() const {return prefs.value("toolSystem",true).toBool();}
    int interval() const {return prefs.value("seconds",2).toInt();}
    Map selected() const {return data.rows[page].value(cursor[page]).toMap();}
    Map version() const {return variants.value(variant).toMap();}
    QString route(bool tool=false) const {return (tool?toolSystem():data.modelSystem)?"system":"direct";}
    List activeJobs(const QString &model={}) const {
        List jobs;
        for (const auto &v : data.rows[Instances]) {
            const auto job=v.toMap();
            if (job.value("state")!="failed" && (model.isEmpty() || job.value("modelId")==model))
                jobs<<v;
        }
        return jobs;
    }
    void stopJob(const Map &job) {
        if (job.value("state")=="stopping") {
            notice=tr("Already stopping","正在停止，请稍候");
            timer.invalidate();
            return;
        }
        question=tr("Stop instance","停止实例")+" · "+str(job,"model")+" · "+str(job,"engine")+
            " :"+str(job,"port")+" · "+idOf(job);
        pending={{"op","stop"},{"generation",job.value("generation")},{"id",idOf(job)}};
    }
    void showJobs(const List &jobs) {
        page=Instances;
        cursor[Instances]=data.rows[Instances].indexOf(jobs.first());
        if (jobs.size()>1) notice=tr("Multiple instances. Select one and press X.","多个实例，请选中目标后按 X 停止");
    }
    void settingsRows() {
        List rows;
        auto add=[&](QString key,QString title,QString value,QString desc){
            rows<<Map{{"id",key},{"title",title},{"value",value},{"description",desc}};
        };
        add("home",tr("Workspace","工作目录"),home(),tr("Set MODELISLE_HOME before launch. No files are moved.","启动前设置 MODELISLE_HOME。不会移动原目录中的文件。"));
        add("model",tr("Model downloads","模型下载"),routeName(data.modelSystem),tr("Workspace default for new model downloads.","工作区内新建模型下载任务的默认路由。"));
        add("toolSystem",tr("Engine downloads","工具下载"),routeName(toolSystem()),tr("Independent route for engine checks and installs in this TUI.","仅用于终端面板内的推理工具检查和安装。"));
        add("light",tr("Theme","外观"),light()?tr("Light","浅色"):tr("Dark","深色"),
            qEnvironmentVariableIsSet("NO_COLOR")?"NO_COLOR":tr("Use a terminal with 256 colors or true color.","推荐使用支持 256 色或真彩色的终端。"));
        add("ascii",tr("Borders","字符集"),simple()?"ASCII":"Unicode",tr("Switch to ASCII if borders misalign over SSH.","SSH 终端框线错位时，可切换为 ASCII 边框。"));
        add("seconds",tr("Refresh","刷新间隔"),interval()?QString::number(interval())+" s":tr("Manual","手动"),tr("Press R to refresh at any time.","慢速 SSH 可以降低刷新频率，随时按 R 刷新。"));
        add("language",tr("Language","界面语言"),
            language=="auto"?tr("System (auto)","跟随系统 (auto)"):language=="zh-CN"?QString("简体中文"):QString("English"),
            tr("Enter cycles through System, Chinese and English. Shared with desktop and CLI.",
               "按 Enter 切换跟随系统、简体中文和英文。与桌面端和命令行共用。"));
        data.rows[Settings]=rows;
    }
    void saveSetting(const QString &key) {
        try {
            QDir().mkpath(path("config"));
            QDir().mkpath(path("run/studio-windows"));
            const bool model=key=="model";
            const bool shared=model || key=="language";
            QLockFile lock(path(shared?"run/studio.lock":"run/tui-settings.lock"));
            lock.setStaleLockTime(0);
            if (!lock.tryLock()) fail(3,tr("Workspace busy","工作目录正忙"));
            std::unique_ptr<Guard> guard;
            if (shared) guard=std::make_unique<Guard>();
            if (guard && !guard->locked) fail(3,tr("Workspace busy","工作目录正忙"));
            QString file=shared?"config/settings.json":"config/tui.json";
            auto next=readConfig(file);
            if (model) next["modelDownloadProxy"]=!data.modelSystem;
            else if (key=="language") {
                const auto &modes=Language::modes;
                next[key]=modes[(modes.indexOf(language)+1)%modes.size()];
            }
            else if (key=="seconds") next[key]=interval()==2?5:interval()==5?0:2;
            else next[key]=!prefs.value(key,key=="toolSystem").toBool();
            if (!write(file,next)) fail(1,tr("Cannot save preferences","无法保存偏好设置"));
            if (model) data.modelSystem=modelProxy(next);
            else if (key=="language") {
                language=next.value(key).toString();
                chinese=Language::chinese(language);
            } else prefs=next;
            settingsRows();
            notice=tr("Saved","已保存");
            timer.invalidate();
        } catch (const Failure &e) {notice=e.message;}
    }
    void loadPreview() {
        if (page!=Sessions) return;
        auto row=selected();
        auto key=idOf(row)+"/"+str(row,"updated");
        if (previewKey==key) return;
        previewKey=key;
        preview.clear();
        if (!row.isEmpty()) {
            auto msgs=History::messages(idOf(row));
            preview=msgs.mid(qMax(0,int(msgs.size())-6));
        }
    }
    void update(Snapshot next) {
        next.rows[Discover]=data.rows[Discover];
        next.rows[Settings]=data.rows[Settings];
        for (int i=0;i<Pages;++i) {
            const auto old=identity(data.rows[i].value(cursor[i]).toMap());
            cursor[i]=qBound(0,cursor[i],qMax(0,int(next.rows[i].size())-1));
            if (old.isEmpty()) continue;
            for (int j=0;j<next.rows[i].size();++j)
                if (identity(next.rows[i][j].toMap())==old) {cursor[i]=j; break;}
        }
        const auto before=data.resources,now=next.resources;
        if (before.total && now.total>before.total && now.idle>=before.idle)
            cpu=qBound(0.,1.-double(now.idle-before.idle)/(now.total-before.total),1.);
        Sample sample{QDateTime::currentMSecsSinceEpoch()};
        if (!next.watts.isNull()) sample.watts=next.watts.toDouble();
        for (const auto &entry : next.rows[Instances]) {
            const auto row=entry.toMap();
            if (!row.contains("tokensPerSecond")) continue;
            double rate=row.value("tokensPerSecond").toDouble();
            sample.speed=qMax(0.,sample.speed)+rate;
            sample.rates[str(row,"generation")]=rate;
        }
        if (!history.isEmpty() && sample.time-history.last().time<500) history.removeLast();
        history<<sample;
        while (!history.isEmpty() && (history.size()>3600 || history.first().time<sample.time-3600000)) history.removeFirst();
        data=std::move(next);
        loadPreview();
        settingsRows();
        if (!data.engines.contains(engine)) engine=data.engines.value(0);
        loading=false;
        dirty=true;
    }
    QString keys() const {
        switch (page) {
        case Models:
            if (!selected().isEmpty() && !activeJobs(idOf(selected())).isEmpty())
                return tr("X Stop   Enter View instance   D DFlash2","X 停止   Enter 查看实例   D DFlash2");
            return tr("S Start   D DFlash2   E Engine","S 启动   D DFlash2   E 切换引擎")+"  "+(engine.isEmpty()?tr("No engine","未安装"):engine);
        case Instances: return tr("C Chat   L Logs   X Stop   T Range","C 对话   L 日志   X 停止   T 时间范围");
        case Downloads: return tr("P Pause / resume   X Cancel","P 暂停或继续   X 取消下载");
        case Images: return tr("P Move up next   X Cancel","P 提至下一张   X 取消生成");
        case Discover: return tr("/ Search  I Type  Enter Versions  A Match  V Next  D Download","/ 搜索   I 类型   Enter 版本   A AI 匹配   V 量化   D 下载");
        case Engines: return tr("U Check all   Enter Install / update   B Roll back","U 检查更新   Enter 安装或更新   B 回退");
        case Sessions: return tr("Enter Continue   X Delete   Z Clear all","Enter 继续对话   X 删除   Z 全部清空");
        default: return tr("Enter Change","Enter 切换设置");
        }
    }

    void chart(Canvas &c,int x,int y,int w,int h,bool power,QString generation={}) const {
        const int n=w-4;
        const auto ink=power?Blue:Mint;
        const bool full=page==Overview && h>=6;
        const QString unit=power?" W":" tok/s";
        auto value=[&](const Sample &s) { return power?s.watts:generation.isEmpty()?s.speed:s.rates.value(generation,-1.); };
        const double last=history.isEmpty()?-1:value(history.last());
        const QString reading=num(last)+unit;
        QString hint;
        if (!full) hint=intervals()[span];
        else if (power) hint=tr("Today ","今日用电 ")+num(data.today.systemWh.value_or(-1))+" Wh";
        else {
            for (int j=0;j<3;++j) {
                if (j) hint+="  ";
                if (j==span) hint+="[";
                hint+=intervals()[j];
                if (j==span) hint+="]";
            }
        }
        c.box(x,y,w,h,power?tr("System power","整机功率"):tr("Generation speed","生成速度"),
              full?QString():hint,full && !power?Mint:Edge,ink);
        const int label=y+(full && h>=11?2:1);
        c.put(x+2,label,n,reading,power?Watts:Speed);
        if (full) {
            if (width(reading)+width(hint)+1>n) hint=power?num(data.today.systemWh.value_or(-1))+" Wh":intervals()[span];
            c.right(x+2,label,n,hint,Dim);
            const QString active="["+intervals()[span]+"]";
            if (!power && hint.contains(active)) {
                const int start=x+2+n-width(hint)+width(hint.left(hint.indexOf(active)));
                c.put(start,label,width(active),active,Speed);
            }
        }
        if (h<4) return;
        const auto bins=chartBins(history,n,minutes[span]*60000,interval(),value);
        const double peak=*std::max_element(bins.cbegin(),bins.cend());
        const int top=label+1+(full && h>=9);
        const int axis=qMin(y+h-2,top+qMax(3,h/4));
        const int baseline=full?axis-1:y+h-2;
        const int rows=baseline-top+1;
        if (full) {
            const QString ago=span==0?tr("-60 s","-60 秒"):"-"+intervals()[span];
            const QString high=tr("Peak ","峰值 ")+num(peak)+unit;
            c.put(x+2,axis,n,ago,Dim);
            c.right(x+2,axis,n,tr("Now","现在"),Dim);
            if (n>=width(high)+2*width(ago)+2) c.put(x+2+(n-width(high))/2,axis,width(high),high,Dim);
            for (int j=0;j<rows;j+=qMax(2,rows/3)) c.rule(x+2,baseline-j,n);
        }
        if (peak<=0) {
            const auto idle=last<0?tr("Waiting for samples","等待有效采样"):tr("Idle","空闲");
            c.put(x+2,top+rows/2,n,idle,Dim);
            return;
        }
        // Leave headroom above the tallest column and keep zero readings flat.
        const int height=rows*8-(rows>=5?4:0);
        for (int i=0;i<n;++i) {
            if (bins[i]<=0) continue;
            c.column(x+2+i,baseline,qMax(1,qRound(bins[i]/peak*height)),power);
        }
    }
    double rate() const {
        double speed=0;
        for (const auto &v : data.rows[Downloads]) speed+=v.toMap().value("speed").toDouble();
        return speed;
    }
    void resources(Canvas &c,int x,int y,int w,int h) const {
        c.box(x,y,w,h,tr("Resources","设备资源"),{},Edge,Blue);
        const auto &r=data.resources;
        const int n=w-4;
        auto percent=[](double value) {return value<0?QString("—"):QString::number(qRound(100*value))+"%";};
        const bool bars=h>=8;
        const int step=h>=11?3:bars?2:1;
        auto item=[&](int index,QString label,double load,QString value,Ink ink) {
            const int line=y+1+index*step+(h>=13);
            if (width(label)+width(value)>=n) value=percent(load);
            c.put(x+2,line,n,label,Dim);
            c.right(x+2,line,n,value,index==0?Speed:Title);
            if (bars) {
                int fill=load<0?0:qRound(qBound(0.,load,1.)*n);
                auto block=c.ascii?u'#':u'▮';
                c.put(x+2,line+1,fill,QString(fill,block),ink);
                c.put(x+2+fill,line+1,n-fill,QString(n-fill,c.ascii?u'-':block),Edge);
            } else if (load>=0) {
                int count=n-width(label)-width(value)-2;
                if (count>1) c.meter(x+3+width(label),line,count,load,ink);
            }
        };
        item(0,device.unified?tr("Unified RAM","统一内存"):"RAM",r.ram,
             r.ram<0 || device.ram<=0?QString("—"):num(r.ram*device.ram)+" / "+num(device.ram)+" GiB",Mint);
        item(1,"CPU",cpu,percent(cpu),Blue);
        item(2,"GPU",r.gpu,percent(r.gpu),Purple);
        if (h>=12) c.put(x+2,y+h-2,n,r.chip.isEmpty()?QSysInfo::currentCpuArchitecture():r.chip,Dim);
    }
    void tasks(Canvas &c,int x,int y,int w,int h) const {
        c.box(x,y,w,h,tr("Tasks","运行任务"),{},Edge,Blue);
        int running=0;
        for (const auto &v : data.rows[Instances]) running+=v.toMap().value("state")=="ready";
        auto task=[&](int row,QString title,QString value,Ink ink) {
            c.put(x+2,y+row,w-5-width(value),title,Dim);
            c.right(x+2,y+row,w-4,value,ink==Text?Title:ink);
        };
        int start=h>=11?2:1,step=h>=10?2:1;
        task(start,tr("Online","在线实例"),QString::number(running)+tr(""," 个"),Mint);
        task(start+step,tr("Downloads","模型下载"),sizeText(rate())+"/s",Blue);
        task(start+2*step,tr("Images","生图队列"),QString::number(data.images.value("items").toList().size())+tr(""," 张"),Purple);
        if (h>=6) {
            if (h>=7) c.rule(x+2,y+h-3,w-4);
            const auto count=data.today.outputTokens;
            task(h-2,tr("Output today","今日输出"),count?QLocale(QLocale::English).toString(*count)+" tokens":QString("—"),Text);
        }
    }
    void overview(Canvas &c,int w,int top,int end) const {
        const int room=end-top;
        const bool wide=w>=84 && room>=16;
        const int count=int(data.rows[Instances].size());
        const int services=room<8?0:qBound(3,count+2+(room>=27?2:0),qMax(3,room/5));
        const int body=room-services;
        if (wide) {
            const int left=(w-1)*61/100;
            const int right=w-1-left;
            const int a=body/2, b=qRound(body*0.53);
            chart(c,0,top,left,a,false);
            chart(c,0,top+a,left,body-a,true);
            resources(c,left+1,top,right,b);
            tasks(c,left+1,top+b,right,body-b);
        } else {
            int plots=body>=13?body-qBound(5,body/3,10):0;
            if (plots) {
                chart(c,0,top,w,plots/2,false);
                chart(c,0,top+plots/2,w,plots-plots/2,true);
            }
            const int left=(w-1)/2;
            resources(c,0,top+plots,left,body-plots);
            tasks(c,left+1,top+plots,w-left-1,body-plots);
        }
        if (!services) return;
        const int y=top+body;
        QString hint=tr("Local","本机");
        if (count>services-2) hint+=tr(" · 2 All instances"," · 2 查看全部");
        c.box(0,y,w,services,tr("Services","当前服务"),hint,Edge,Blue);
        const int first=y+1+qMax(0,(services-2-qMax(1,count))/2);
        if (!count) c.put(2,first,w-4,tr("No instances   1 Models","暂无运行实例   1 选择模型"),Dim);
        for (int i=0;i<count && first+i<end-1;++i) {
            const auto m=data.rows[Instances][i].toMap();
            const int line=first+i;
            const bool ready=str(m,"state")=="ready";
            c.put(2,line,1,c.ascii?"*":"●",ready?Mint:Amber);
            c.put(4,line,w-42,str(m,"model"),ready?Mint:Text);
            c.put(w-37,line,11,str(m,"engine"));
            c.put(w-25,line,7,":"+str(m,"port"),Blue);
            c.right(w-18,line,16,ready?num(m.value("tokensPerSecond",-1).toDouble())+" tok/s":stateText(str(m,"state")));
        }
    }
    QStringList titles() const {
        return {tr("Local models","本地模型"),tr("Instances","运行实例"),tr("Downloads","下载任务"),
            tr("Image queue","生成队列"),tr("Search results","搜索结果"),tr("Engines","推理工具"),
            tr("Conversations","本地会话"),tr("Preferences","偏好设置"),tr("Overview","运行总览")};
    }
    void rows(Canvas &c,int w,int y,int h) const {
        const List &items=data.rows[page];
        int at=cursor[page];
        c.box(0,y,w,h,titles()[page],QString("%1 / %2").arg(items.isEmpty()?0:at+1).arg(items.size()));
        auto row=[&](int line,QString label,QString mid,QString last,QString sub={},bool active=false,bool header=false){
            const int right=w- (page==Images?qMin(w/2,22):page==Settings? w*2/3 : 15);
            const int middle=page==Settings?right:right-(page==Images?14:15);
            auto ink=[&](Ink normal){return active?Focus:header?Dim:normal;};
            if (active) c.fill(1,line,w-2,Focus);
            c.put(2,line,middle-3,(active?"> ":"  ")+label,ink(Text));
            if (page!=Settings) c.put(middle,line,right-middle-1,mid,ink(Purple));
            c.right(right,line,w-right-2,last,ink(Blue));
            if (!sub.isEmpty()) {
                if (active) c.fill(1,line+1,w-2,Focus);
                c.put(4,line+1,w-6,sub,ink(Dim));
            }
        };
        const QStringList first{tr("Model / author","模型 / 作者"),tr("Model / engine","模型 / 引擎"),"",tr("Job","任务"),tr("Model / author","模型 / 作者"),tr("Engine","工具"),tr("Title / model","标题 / 模型"),tr("Setting","设置项")};
        const QStringList mid{tr("Quant","量化"),tr("State","状态"),"",tr("Resolution","分辨率"),tr("Scale","规模"),tr("Installed","本地版本"),tr("Engine","引擎"),""};
        const QStringList last{tr("Size","大小"),tr("Port / tok/s","端口 / tok/s"),"",tr("State / time","状态 / 耗时"),tr("Downloads","下载量"),tr("State","状态"),tr("Updated","最近时间"),tr("Value","当前值")};
        int top=y+1, bottom=y+h-1;
        if (page!=Downloads && h>=5) row(top++,first[page],mid[page],last[page],{},false,true);
        int step=page==Downloads && bottom-top>=3?3:page!=Settings && bottom-top>=6?2:1;
        int count=qMax(1,(bottom-top)/step);
        int start=qMin(qMax(0,at-count/2),qMax(0,int(items.size())-count));
        if (items.isEmpty()) c.put(3,top,w-6,loading?tr("Loading…","读取中…"):page==Discover?
            tr("Press / to search","按 / 输入模型名或作者"):tr("No entries","暂无记录"),Dim);
        for (int i=start;i<items.size() && i<start+count;++i) {
            int line=top+(i-start)*step;
            const auto m=items[i].toMap();
            bool active=i==at;
            QString a,b,d,sub;
            switch (page) {
            case Models:
                a=str(m,"name"); b=str(m,"quant"); d=bytes(m,"bytes"); sub=str(m,"author",str(m,"cliAlias"));
                if (const auto jobs=activeJobs(idOf(m)); !jobs.isEmpty()) {
                    const auto state=str(jobs.first().toMap(),"state");
                    sub=(state=="ready"?tr("Running","运行中"):stateText(state))+" · "+sub;
                }
                break;
            case Instances:
                a=str(m,"model"); b=stateText(str(m,"state")); sub=str(m,"engine");
                d=":"+str(m,"port")+" "+num(m.value("tokensPerSecond",-1).toDouble());break;
            case Images:
                a=str(m,"name"); b=resolution(m);
                d=stateText(str(m,"state"))+"  "+(m.contains("seconds")?num(m.value("seconds").toDouble())+"s":"—");
                sub=str(m,"prompt");break;
            case Downloads: {
                a=str(m,"name"); b=stateText(phase(m)); d=percent(m);
                if (step<3) break;
                row(line,a,b,d,{},active);
                const auto total=m.value("total").toLongLong();
                const auto done=m.value("done").toLongLong();
                c.meter(4,line+1,w-7,total>0?double(done)/total:0,phase(m)=="paused"?Amber:Mint);
                c.put(4,line+2,w-21,sizeText(done)+" / "+bytes(m,"total"),Dim);
                c.right(w-17,line+2,15,sizeText(m.value("speed").toLongLong())+"/s",Blue);
                continue;
            }
            case Discover:
                a=str(m,"repo").section('/',1); sub=str(m,"repo").section('/',0,0);
                b=str(m,"size"); d=QLocale(QLocale::English).toString(m.value("downloads").toLongLong());break;
            case Engines: {
                a=str(m,"name"); b=str(m,"current");
                auto checked=m.value("imageTool").toBool()?m:latest.value(identity(m)).toMap();
                d=m.value("checking").toBool()?tr("Checking","检查中"):m.value("custom").toBool()?tr("Custom","自定义"):b=="—"?tr("Not installed","未安装"):
                    !checked.contains("version")?tr("Installed","已安装"):checked.value("available").toBool()?tr("Update","可更新"):tr("Current","已最新");
                sub=ui(m.value("choices").toStringList().value(m.value("choice").toInt()));break;
            }
            case Sessions: a=str(m,"title"); b=str(m,"engine"); d=stamp(m); sub=str(m,"model");break;
            case Settings: a=str(m,"title"); d=str(m,"value");break;
            }
            row(line,a,b,d,step>1?sub:QString(),active);
        }
    }

    void details(Canvas &c,int x,int y,int w,int h) const {
        auto m=selected();
        auto id=identity(m);
        QStringList headings{tr("Model details","模型详情"),tr("Instance details","实例详情"),tr("Task details","任务详情"),
            tr("Generation details","生成详情"),tr("Quantization","选择量化"),tr("Versions","版本信息"),
            tr("Conversation preview","会话预览"),tr("Setting details","设置说明")};
        int end=y+h-1;
        auto extra=[&](int n) {
            if (h>=n+10 && !m.isEmpty()) {h-=n;return n;}
            return 0;
        };
        int lower=page==Models?extra(9):page==Downloads?extra(5):page==Discover?extra(6):
                  page==Engines || page==Settings?extra(6):0;
        if (lower) end-=lower;
        c.box(x,y,w,h,headings[page]);
        int i=y+1;
        auto line=[&](QString s,Ink ink=Text) { if (i<end) c.put(x+2,i++,w-4,s,ink); };
        auto pair=[&](QString k,QString v,Ink ink=Text){
            if (i>=end) return;
            int n=qMin(w/2,width(k)+1);
            c.put(x+2,i,n-1,k,Dim);
            c.right(x+2+n,i++,w-n-4,v,ink);
        };
        auto paragraph=[&](QString s,Ink ink=Dim){
            for (auto &l : wrap(s,w-4)) line(l,ink);
        };
        auto panel=[&](QString title){
            if (!lower) return;
            i=end+2;
            c.box(x,end+1,w,lower,title);
            end+=lower;
        };
        if (m.isEmpty()) {
            if (page==Discover) line(tr("Select a repository first","选择模型后显示版本"),Dim);
            if (page==Downloads) pair(tr("Total speed","总网速"),sizeText(rate())+"/s",Blue);
            return;
        }
        switch (page) {
        case Models: {
            line(str(m,"name")+(lower?"":"   "+str(m,"cliAlias")),Mint);
            line("ID  "+id);
            line(str(m,"repo"),Dim);
            if (lower) pair(tr("Alias","别名"),str(m,"cliAlias"),Mint);
            const auto job=activeJobs(id).value(0).toMap();
            const auto current=job.isEmpty()?engine:str(job,"engine");
            pair(tr("Engine","推理引擎"),current.isEmpty()?"—":current,Purple);
            if (!job.isEmpty()) pair(stateText(str(job,"state")),":"+str(job,"port"),Mint);
            pair(tr("Context","上下文"),job.isEmpty()?QString::number(LaunchProfile::context(
                 LaunchProfile::saved(current,id))):str(job,"context"),Blue);
            pair(tr("Vision file","视觉组件"),m.value("vision").toBool()?tr("Present","已配置"):tr("None","无"));
            pair(tr("Quantization","量化版本"),str(m,"quant")+" "+ui(str(m,"editionLabel","")),Purple);
            pair(tr("Files","文件数量"),str(m,"parts"));
            panel(tr("Memory estimate","内存预估"));
            double gb=m.value("bytes").toDouble()/1073741824.;
            pair(tr("Weights","所选权重"),bytes(m,"bytes"),gb>device.budget()?Amber:Blue);
            qint64 active=0;
            for (const auto &item : data.rows[Instances]) {
                const auto job=item.toMap();
                if (job.value("state")!="failed" && job.value("modelId")!=id)
                    active+=job.value("weightBytes").toLongLong();
            }
            if (lower) pair(tr("Other instances","其他实例"),sizeText(active));
            gb+=active/1073741824.;
            pair(tr("Budget","建议预算"),num(device.budget())+" GiB");
            pair(tr("RAM","物理内存"),num(device.ram)+" GiB");
            if (device.ram>0 && gb>0 && i<end) c.meter(x+2,i++,w-4,gb/device.ram,gb>device.budget()?Amber:Mint);
            if (gb>device.budget()) line(tr("Over budget · KV cache extra","超出预算 · 缓存另需内存"),Amber);
            break;
        }
        case Instances:
            line(str(m,"model"),Mint);
            line("127.0.0.1:"+str(m,"port")+"/v1",Blue);
            pair("PID",str(m,"pid")); pair(tr("Engine","推理引擎"),str(m,"engine"),Purple);
            pair(tr("Context","上下文"),str(m,"context"));
            pair(tr("Resident","常驻内存"),bytes(m,"residentBytes"),Blue);
            pair(tr("Weights","权重"),bytes(m,"weightBytes"));
            pair(tr("Tokens in / out","输入 / 输出"),str(m,"inputTokens")+" / "+str(m,"outputTokens"));
            pair(tr("Est. power","估算功率"),num(m.value("watts",-1).toDouble())+" W",Mint);
            paragraph(ui(str(m,"error","")),Red);
            break;
        case Downloads: {
            line(str(m,"name"),Mint);
            pair(tr("Quant","量化版本"),str(m,"quant"),Purple);
            pair(tr("Route","网络路由"),str(m,"route"),Blue);
            pair(tr("Files","文件进度"),str(m,"index")+" / "+str(m,"count"));
            pair(tr("Progress","已下载"),sizeText(m.value("done").toLongLong())+" / "+bytes(m,"total"));
            double speed=m.value("speed").toDouble();
            double remaining=m.value("total").toDouble()-m.value("done").toDouble();
            pair(tr("Remaining","剩余时间"),speed>0 && remaining>0?QString::number(qCeil(remaining/speed))+" s":"—");
            if (m.contains("error")) paragraph(ui(str(m,"error","")),Red);
            panel(tr("Overview","下载概览"));
            pair(tr("Total speed","总网速"),sizeText(rate())+"/s",Blue);
            int active=0;
            for (const auto &v : data.rows[Downloads]) active+=phase(v.toMap())=="downloading";
            pair(tr("Downloading","正在下载"),QString::number(active),Mint);
            break;
        }
        case Images:
            line(str(m,"name"),Mint);
            pair(tr("Resolution","分辨率"),resolution(m),Blue);
            pair(tr("Elapsed","单张耗时"),m.contains("seconds")?num(m.value("seconds").toDouble())+" s":
                str(m,"state")=="running"?ui(str(data.images,"progress")):"—");
            paragraph(str(m,"prompt"),Text);
            pair(tr("Steps","采样步数"),str(m,"steps")); pair("CFG",str(m,"cfg")); pair("Seed",str(m,"seed"));
            pair(tr("Energy","用电"),str(m,"wh")+" Wh");
            if (m.contains("reason")) paragraph(str(m,"reason"),Red);
            if (m.contains("path")) paragraph(str(m,"path"));
            break;
        case Discover: {
            line(str(m,"repo"),Blue);
            if (variants.isEmpty()) {line(tr("Enter  Load versions","Enter  查看可用版本"),Dim);break;}
            int count=qMax(1,end-i-(lower?0:4));
            int first=qBound(0,variant-count/2,qMax(0,int(variants.size())-count));
            for (int j=first;j<first+count && j<variants.size();++j) {
                auto v=variants[j].toMap();
                const auto label=str(v,"quant");
                if (imageSearch) {
                    const auto suffix=(recommend==j?QString("AI "):QString())+bytes(v,"bytes");
                    c.put(x+2,i,w-5-width(suffix),(variant==j?"> ":"  ")+tail(label,w-9-width(suffix)),variant==j?Mint:Text);
                    c.right(x+2,i++,w-4,suffix,Blue);
                } else pair((variant==j?"> ":"  ")+label,(recommend==j?"AI  ":"")+bytes(v,"bytes"),variant==j?Mint:Text);
            }
            panel(tr("Download plan","下载计划"));
            auto v=version();
            line(ui(str(v,"editionLabel",""))+" "+idOf(v),Purple);
            if (imageSearch) {
                pair(tr("Route","模型下载"),routeName(data.modelSystem),Blue);
                line(tr("D  Review files and dependencies","D  核对文件与依赖"),Mint);
                line(str(v,"quant"),Purple);
                break;
            }
            auto file=v.value("files").toList().value(0).toMap();
            line(QFileInfo(str(file,"path")).fileName(),Dim);
            pair(tr("Projectors","可用视觉组件"),QString::number(v.value("projectors").toList().size()));
            pair(tr("Model downloads","模型下载"),routeName(data.modelSystem),Blue);
            if (recommend<0) line(tr("Manual selection","需手动选择版本"),Amber);
            break;
        }
        case Engines: {
            auto checked=m.value("imageTool").toBool()?m:latest.value(id).toMap();
            line(str(m,"name"),Mint);
            pair(tr("Installed","本地版本"),str(m,"current"));
            pair(tr("Latest","最新版本"),str(checked,"version",tr("U Check","U 检查")),Mint);
            pair(tr("Rollback","可回退版本"),str(m,"backup"));
            pair(tr("Route","工具下载"),routeName(toolSystem()),Blue);
            if (m.contains("error")) paragraph(ui(str(m,"error")),Red);
            paragraph(str(m,"directory"));
            panel(tr("Platform","平台匹配"));
            line(QSysInfo::prettyProductName()+" · "+QSysInfo::currentCpuArchitecture(),Blue);
            auto choices=m.value("choices").toStringList();
            for (auto &choice : choices) choice=ui(choice);
            paragraph(choices.join(" / "));
            break;
        }
        case Sessions: {
            line(str(m,"title"),Mint);
            line(str(m,"model")+" · "+stamp(m),Dim);
            const auto &msgs=preview;
            for (int j=qMax(0,int(msgs.size())-qMin(4,(end-i)/2));j<msgs.size();++j) {
                auto msg=msgs[j].toMap();
                bool user=msg.value("role")=="user";
                line(user?tr("You","你"):tr("Assistant","助手"),user?Blue:Mint);
                line(str(msg,"content"));
            }
            break;
        }
        case Settings:
            line(str(m,"title"),Mint);
            paragraph(str(m,"value"),Blue);
            paragraph(str(m,"description"));
            if (lower) {
                panel(tr("Terminal","终端信息"));
                pair(tr("Terminal type","终端类型"),qEnvironmentVariable("TERM","VT"));
                pair(tr("Session","会话"),qEnvironmentVariableIsSet("SSH_CONNECTION")?"SSH":tr("Local","本地"));
                pair(tr("Platform","平台"),QSysInfo::prettyProductName(),Blue);
                pair(tr("Character set","字符集"),simple()?"ASCII":"Unicode");
            }
            break;
        }
    }
    void guide(Canvas &c,int w,int h) const {
        c.put(2,0,w-4,tr("Keyboard shortcuts","快捷键"),Mint);
        const QStringList heads{tr("Navigation","导航"),tr("Models and instances","模型与实例"),tr("Tasks and discovery","任务与发现"),tr("Tools and sessions","工具与会话")};
        const QList<QStringList> lines{
            {"0–8   "+tr("Switch page","跳转到指定页面"),"Tab   "+tr("Next page","切换页面"),
             "J/K   "+tr("Select","选择上一条或下一条"),"R     "+tr("Refresh","刷新"),"Q     "+tr("Quit","退出")},
            {"S/E   "+tr("Start / engine","启动 / 切换引擎"),"C     "+tr("Chat","终端对话"),"L/F   "+tr("Logs / filter","日志 / 筛选级别"),
             "X     "+tr("Stop instance","停止实例"),"T     "+tr("Chart range","时间范围")},
            {"P     "+tr("Pause / resume / promote","暂停 / 继续 / 提前"),"X     "+tr("Cancel","取消任务"),"/     "+tr("Search","搜索模型"),
             "A/V   "+tr("Match / version","匹配 / 版本"),"D     "+tr("Download plan","下载计划")},
            {"U     "+tr("Check engines","检查工具更新"),"B     "+tr("Roll back","版本回退"),"Enter "+tr("Confirm / continue","确认 / 继续对话"),
             "X/Z   "+tr("Delete / clear chats","删除 / 清空会话"),"Esc   "+tr("Cancel / back","取消 / 返回")}};
        int half=(h-2)/2;
        for (int j=0;j<4;++j) {
            int x=j%2*(w/2),y=1+j/2*half;
            c.box(x,y,w/2,half,heads[j]);
            for (int i=0;i<lines[j].size() && i<half-2;++i) c.put(x+2,y+1+i,w/2-4,lines[j][i],i%2?Dim:Text);
        }
        c.put(2,h-1,w-4,tr("Esc Back   ? Back","Esc 返回   ? 返回"),Blue);
    }

    void reader(Canvas &c,int w,int h) const {
        const bool logs=!logId.isEmpty();
        c.box(0,2,w,h-4,logs?tr("Instance logs","实例日志"):tr("Terminal chat","终端对话"),logs?logId:str(chat,"model"));
        auto label=logs?tr("F Filter","F 筛选")+"   ["+filters()[filter]+"]":
            str(chat,"engine")+"   "+num(chat.value("tokensPerSecond",-1).toDouble())+" tok/s";
        c.put(2,3,w-4,label,Blue);
        c.rule(2,4,w-4);
        QList<QPair<QString,Ink>> lines;
        auto add=[&](QString s,Ink ink){
            for (auto &l : wrap(s,w-4)) lines.append({l,ink});
        };
        if (logs) {
            for (auto &l : data.logs) {
                if (filter && !l.contains(filters()[filter],Qt::CaseInsensitive)) continue;
                add(l,l.contains("WARN",Qt::CaseInsensitive)?Amber:l.contains("ERROR",Qt::CaseInsensitive)?Red:Text);
            }
        } else {
            auto message=[&](bool user,QString content) {
                add(user?tr("You","你"):tr("Assistant","助手"),user?Blue:Mint);
                for (auto &l : content.split('\n')) add(l,Text);
            };
            for (const auto &v : transcript) message(v.toObject()["role"]=="user",v.toObject()["content"].toString());
            if (streaming) message(false,answer);
        }
        int count=h-(logs?8:10);
        int start=qMax(0,int(lines.size())-count-scroll);
        for (int i=0;i<count && i+start<lines.size();++i) c.put(2,i+5,w-4,lines[start+i].first,lines[start+i].second);
        if (!logs) {
            c.rule(2,h-5,w-4);
            c.put(2,h-4,w-4,streaming?tr("Generating…  Esc Cancel","生成中…  Esc 中止"):"> "+tail(input,w-8)+"_",Mint);
        }
        c.put(1,h-2,w-2,ui(notice),Amber);
        c.put(1,h-1,w-2,logs?tr("PgUp/PgDn Scroll    Esc Back","PgUp/PgDn 滚动   Esc 返回"):
            tr("Enter Send   /clear Reset   /exit Back","Enter 发送   /clear 重置上下文   /exit 返回"),Dim);
    }
    static QString tail(QString value,int n) {
        if (width(value)<=n) return value;
        QTextBoundaryFinder f(QTextBoundaryFinder::Grapheme,value);
        f.toEnd();
        auto end=value.size();
        for (auto i=f.toPreviousBoundary();i>=0;i=f.toPreviousBoundary()) {
            n-=cells(QStringView(value).sliced(i,end-i));
            if (n<0) break;
            end=i;
        }
        return value.mid(end);
    }
    QString draftModel, draftEngine, draftQuery;
    List draftRows;
    int draftIndex=0;
    void loadDrafts() {
        draftIndex=0;
        draftRows.clear();
        notice.clear();
        submit({{"op","draftSearch"},{"id",draftModel},{"engine",draftEngine},{"query",draftQuery},{"proxy",route()}});
    }
    void draftView(Canvas &c,int w,int h) const {
        c.box(0,0,w,h-3,"DFlash2 · "+draftModel,draftEngine+"   "+DraftFiles::format(draftEngine));
        c.put(2,1,w-4,"/ "+(searching?tail(input,w-8)+"_":draftQuery.isEmpty()?
              tr("Search author, repository or URL","搜索作者、仓库或网址"):draftQuery),searching?Mint:Blue);
        c.rule(2,2,w-4);
        int count=(h-7)/2, first=qMax(0,draftIndex-count+1);
        if (draftRows.isEmpty() && !busy) c.put(2,4,w-4,tr("No matching draft","未找到匹配的草稿模型"),Dim);
        for (int j=first;j<first+count && j<draftRows.size();++j) {
            const auto r=draftRows.at(j).toMap();
            int y=3+(j-first)*2;
            auto state=str(r,"status");
            const auto label=state=="linked"?tr("Linked","已关联"):state=="installed"?tr("Local","已下载"):
                             state=="update"?tr("Update","可更新"):tr("Download","可下载");
            if (j==draftIndex) c.fill(1,y,w-2,Tab);
            c.put(2,y,w-14,(j==draftIndex?"> ":"  ")+str(r,"repo"),j==draftIndex?Mint:Text);
            c.right(w-12,y,10,label,state=="linked"?Mint:Blue);
            const auto warning=r.value("compatibility")=="unknown"?tr("Unverified ","兼容性未知 "):QString();
            const auto info=warning+str(r,"quant","")+"  "+bytes(r,"bytes")+"  ";
            c.put(4,y+1,w-6,info+tail(str(r,"file"),qMax(5,w-8-width(info))),Dim);
        }
        c.put(1,h-3,w-2,busy?tr("Searching…","正在查询…"):notice,Amber);
        c.put(1,h-2,w-2,tr("/ Search   E Engine   R Refresh   ↑↓ Choose","/ 搜索   E 切换工具   R 刷新   ↑↓ 选择"),Mint);
        c.put(1,h-1,w-2,searching?tr("Enter Search   Esc Cancel","Enter 搜索   Esc 取消"):
              tr("Enter Review or check   Esc Back","Enter 核对关联或检查更新   Esc 返回"),Blue);
    }
    void draftKey(int key) {
        const int last=qMax(0,int(draftRows.size())-1);
        if (key==27) {draftModel.clear();draftRows.clear();notice.clear();}
        else if (key=='/') {searching=true;input=draftQuery;}
        else if (key==Terminal::Up || key=='k') draftIndex=qMax(0,draftIndex-1);
        else if (key==Terminal::Down || key=='j') draftIndex=qMin(last,draftIndex+1);
        else if (key=='r' || key=='R') loadDrafts();
        else if (key=='e' || key=='E') {
            const auto tools=DraftFiles::engines();
            for (int i=0;i<tools.size();++i) if (idOf(tools[i].toMap())==draftEngine) {
                draftEngine=idOf(tools[(i+1)%tools.size()].toMap());
                loadDrafts();
                break;
            }
        } else if (isEnter(key) && !draftRows.isEmpty()) {
            const auto row=draftRows.at(draftIndex).toMap();
            if (row.value("status")=="linked") {draftQuery=str(row,"repo");loadDrafts();return;}
            question=draftModel+" · "+draftEngine+" · "+route()+" / "+bytes(row,"downloadBytes")+
                "   "+str(row,"previous")+" → "+str(row,"repo")+" / "+str(row,"file")+
                tr("  Confirm compatibility. Keep old files.","  请确认兼容性，原文件会保留。");
            pending={{"op","download"},{"action","updateDraft"},{"model",Map{{"id",draftModel}}},
                     {"metadata",row.value("metadata")},{"choice",row.value("choice")},{"base",row.value("base")},{"proxy",route()}};
        }
    }
    void dialog(Canvas &c,int w,int h) const {
        int n=qMin(w-2,78);
        auto lines=wrap(question,n-4);
        if (!memory.isEmpty()) {
            for (auto &part : memory.split(chinese?"，":", ")) lines+=wrap(part,n-4);
        }
        if (pending.value("op")=="start" && memory.isEmpty()) {
            auto m=selected();
            if (idOf(m)==pending.value("modelId")) {
                lines<<str(m,"name")+"   "+str(m,"quant")+"   "+bytes(m,"bytes");
                lines<<tr("Budget","建议预算")+" "+num(device.budget())+" GiB   RAM "+num(device.ram)+" GiB";
            }
        }
        if (pending.value("action")=="pull") {
            auto m=pending.value("model").toMap();
            lines<<idOf(m);
            for (auto v : m.value("files").toList()) {
                auto f=v.toMap();
                lines+=wrap(str(f,"role")+"  "+str(f,"path")+"  "+bytes(f,"size"),n-4);
            }
        }
        int height=qMin(h,int(lines.size())+5), x=(w-n)/2, y=(h-height)/2;
        for (int i=0;i<height;++i) c.fill(x,y+i,n);
        int start=qMin(scroll,int(lines.size())-height+5);
        c.box(x,y,n,height,tr("Confirm","确认操作"),lines.size()>height-5?"PgUp/PgDn":"");
        for (int i=0;i<height-5;++i) c.put(x+2,y+1+i,n-4,lines[start+i],i==0 || !memory.isEmpty()?Amber:Text);
        c.rule(x+2,y+height-3,n-4);
        c.put(x+2,y+height-2,n-4,tr("Enter Confirm   Esc Cancel","Enter 确认   Esc 取消"),Mint);
    }
    QStringList render(QSize size) const {
        int w=qBound(1,size.width()-1,240),h=qBound(1,size.height(),100);
        if (w<47 || h<12) return {tr("Resize to 48x12 · Q quit","请放大到 48×12 · Q 退出").left(w)};
        Canvas c(w,h,simple(),light());
        if (!draftModel.isEmpty()) {
            draftView(c,w,h);
            if (!pending.isEmpty()) dialog(c,w,h);
            return c.lines();
        }
        if (help) { guide(c,w,h);return c.lines(); }
        const bool homePage=page==Overview;
        const bool spacious=homePage && h>=35;
        const int tabRow=spacious?2:1;
        const int dashboardTop=tabRow+(spacious?3:2);
        const QString brand=simple()?"> ModelIsle":"◢▲ ModelIsle";
        c.put(1,0,14,brand,Speed);
        if (w>=65) c.put(2+width(brand),0,18,"v" STUDIO_VERSION,Dim);
        QString status=loading?tr("Loading","正在读取"):data.pid?
            (simple()?QString("* "):QString("● "))+tr("Online","在线")+"  PID "+QString::number(data.pid):tr("Daemon stopped","后台未启动");
        if (data.gateway && w>=76) status+="  API :"+QString::number(data.gateway);
        if (data.api && w>=96) status+="  Images :"+QString::number(data.api);
        c.right(w>=65?30:15,0,w-(w>=65?31:16),status,data.pid?Mint:Dim);
        if (!logId.isEmpty() || !chat.isEmpty()) {reader(c,w,h);return c.lines();}
        const QStringList tabs=chinese?QStringList{"总览","模型","实例","下载","生图","发现","工具","会话","设置"}:
            QStringList{"Home","Models","Instances","Downloads","Images","Find","Engines","Chats","Prefs"};
        const bool narrow=w<(chinese?72:97);
        const int active=homePage?0:page+1;
        c.rule(0,tabRow+1,w);
        for (int j=0;j<9;++j) {
            bool current=j==active;
            const int x=narrow?j*3+(j>active?14:0):j*w/9;
            const int cell=narrow?(current?17:3):(j+1)*w/9-x;
            QString text=QString::number(j);
            if (!narrow || current) text+=" "+tabs[j];
            if (current) {
                c.fill(x,tabRow,cell,Tab);
                c.put(x,tabRow+1,cell,QString(cell,c.ascii?u'=':u'━'),Mint);
                if (qEnvironmentVariableIsSet("NO_COLOR") && width(text)+2<=cell) text="["+text+"]";
            }
            const int pad=qMax(0,(cell-width(text))/2);
            c.put(x+pad,tabRow,cell-pad,text,current?Tab:Dim);
        }
        const int end=h-3;
        if (homePage) {
            const QString msg=ui(notice.isEmpty()?data.error:notice);
            const int boundary=h-2-(!msg.isEmpty());
            overview(c,w,dashboardTop,boundary);
            if (!msg.isEmpty()) c.put(1,boundary,w-2,msg,Amber);
            c.rule(0,h-2,w);
            const QString tail=tr("? Help   Q Quit","? 帮助   Q 退出");
            const bool canStop=!activeJobs().isEmpty();
            const QString shortcuts=canStop?
                (w>=70?tr("X Stop   T Range   2 Instances   R Refresh","X 停止   T 时间范围   2 实例   R 刷新"):
                       tr("X Stop   2 Instances","X 停止   2 实例")):w>=70?
                tr("T Range   2 Instances   Tab Switch   R Refresh","T 时间范围   2 实例   Tab 切页   R 刷新"):
                tr("T Range   Tab Switch","T 时间范围   Tab 切页");
            auto legend=[&](int x,const QString &labels) {
                for (const auto &part:labels.split("   ")) {
                    auto key=part.section(' ',0,0);
                    c.put(x,h-1,width(key),key,Speed);
                    c.put(x+width(key),h-1,width(part)-width(key),part.mid(key.size()),Title);
                    x+=width(part)+3;
                }
            };
            legend(1,shortcuts);
            legend(w-1-width(tail),tail);
            if (!pending.isEmpty()) dialog(c,w,h);
            return c.lines();
        }
        {
            const bool split=w>=95;
            int left=split?w*61/100:w;
            int top=3,bottom=split?end:3+qMax(3,(end-3)*55/100);
            if (page==Discover && bottom-top>=6) {
                c.box(0,top,left,3,tr("Search models","搜索模型"),imageSearch?tr("Images","图片生成"):tr("Language · GGUF","语言模型 · GGUF"));
                c.put(2,top+1,left-4,"/ "+(searching?tail(input,left-9)+"_":term),searching?Mint:Blue);
                top+=3;
            }
            int detailTop=bottom;
            if (page==Instances && bottom-top>=12) {
                int plot=qMin(10,(bottom-top)/2);
                bottom-=plot;
                chart(c,0,bottom,left,plot,false,str(selected(),"generation"));
            }
            if (page==Models && bottom-top>=10 && activeJobs(idOf(selected())).isEmpty()) {
                int height=qBound(3,int(data.engines.size())+2,6);
                bottom-=height;
                c.box(0,bottom,left,height,tr("Inference engine","推理引擎"),tr("E Switch","E 切换"));
                int r=bottom+1;
                if (data.engines.isEmpty()) c.put(2,r,left-4,tr("6  Install an engine","6  安装推理工具"),Dim);
                for (const auto &name : data.engines) {
                    if (r>=bottom+height-1) break;
                    Map tool;
                    for (const auto &v : data.tools) if (idOf(v.toMap())==name) tool=v.toMap();
                    bool on=engine==name;
                    c.put(2,r,left/2-3,(on?(simple()?"* ":"◉ "):(simple()?"  ":"○ "))+str(tool,"name",name),on?Mint:Dim);
                    c.right(left/2,r++,left-left/2-2,str(tool,"current")+"   "+ui(tool.value("choices").toStringList().value(tool.value("choice").toInt())),Dim);
                }
            }
            rows(c,left,top,bottom-top);
            if (!split && end-detailTop<4) c.put(2,end-2,w-4,"ID  "+identity(selected()),Blue);
            if (split) details(c,left+1,3,w-left-1,end-3);
            else if (end-detailTop>=4) details(c,0,detailTop,w,end-detailTop);
        }
        c.put(1,h-3,w-2,searching?"/ "+tail(input,w-7)+"_":keys(),Mint);
        c.put(1,h-2,w-2,busy?tr("Working…","正在执行…"):ui(notice.isEmpty()?data.error:notice),Amber);
        c.put(1,h-1,w-2,searching?tr("Enter Search   Esc Back","Enter 搜索   Esc 返回"):
            tr("Tab Switch   ↑↓ Select   R Refresh   ? Help   Q Quit","Tab 切换   ↑↓ 选择   R 刷新   ? 帮助   Q 退出"),Blue);
        if (!pending.isEmpty()) dialog(c,w,h);
        return c.lines();
    }

    void submit(Map req) {
        submitted=std::move(req);
        busy=true;
        action=QtConcurrent::run(act,submitted);
    }
    void downloadPlan() {
        auto m=version();
        if (m.isEmpty()) {notice=tr("Press Enter for versions","请按 Enter 加载版本");return;}
        if (imageSearch) {
            submit({{"op","image"},{"action","plan"},{"catalog",true},{"id",idOf(m)},{"proxy",route()}});
            return;
        }
        for (const auto &v : data.rows[Models]) if (idOf(v.toMap())==idOf(m)) {
            notice=tr("Already installed","本地已安装");return;
        }
        auto match=Match::language(device,{m});
        List files;
        qint64 total=0;
        for (const auto &file : m.value("files").toList())
            if (file.toMap().value("role")=="weight") files<<file;
        if (files.isEmpty()) {notice=tr("No weights","没有主权重");return;}
        if (match.value("vision").toBool()) files<<m.value("projectors").toList().at(match.value("projector").toInt());
        for (const auto &f : files) total+=f.toMap().value("size").toLongLong();
        m.remove("projectors");
        m["files"]=files;
        question=str(m,"repo")+" · "+str(m,"quant")+" · "+sizeText(total)+" · "+routeName(data.modelSystem);
        if (!match.value("ok").toBool()) question+=" · "+str(match,"reason");
        pending={{"op","download"},{"action","pull"},{"model",m},{"proxy",route()}};
    }
    void openChat(const Map &instance,QString sid={}) {
        if (instance.value("state")!="ready") {
            notice=tr("Start a matching instance first","请先启动对应模型和引擎的实例");
            return;
        }
        transcript={};
        if (!sid.isEmpty()) {
            auto messages=History::messages(sid);
            if (messages.isEmpty()) {notice=tr("Conversation unavailable","会话不可用");return;}
            for (const auto &v : messages) {
                auto m=v.toMap();
                if (m.value("image").toBool()) {
                    notice=tr("Image context unavailable","缺少历史图片，无法继续此会话");return;
                }
                transcript.append(QJsonObject{{"role",str(m,"role")},{"content",str(m,"content","")}});
            }
        }
        input.clear();
        session=sid;
        chat=instance;
        scroll=0;
    }
    void sendMessage() {
        auto prompt=input;
        input.clear();
        notice.clear();
        scroll=0;
        if (prompt=="/exit") {chat.clear();timer.invalidate();return;}
        if (prompt=="/clear") {session.clear();transcript={};return;}
        if (prompt.trimmed().isEmpty()) return;
        transcript.append(QJsonObject{{"role","user"},{"content",prompt}});
        streaming=true;
        answer.clear();
        screen.draw(render(screen.size()));
        QElapsedTimer frame;
        frame.start();
        try {
            answer=streamReply(chat,transcript,[&](const QString &token){
                answer+=token;
                if (frame.hasExpired(75)) {screen.draw(render(screen.size()));frame.restart();}
            },[&]{
                int key=screen.key(true,0);
                if (key==Terminal::Quit) quit=true;
                return quit || key==27 || key==3;
            });
            transcript.append(QJsonObject{{"role","assistant"},{"content",answer}});
            if (!answer.isEmpty() && !History::append(str(chat,"engine"),Ipc::archiveKey(chat),session,prompt,answer,false))
                notice=tr("Cannot save conversation","会话保存失败");
        } catch (const Failure &e) {
            notice=e.message;
            transcript.removeLast();
            input=prompt;
        }
        streaming=false;
    }
    void edit(int key) {
        if (key==27) {
            input.clear();
            searching=false;
            chat.clear();
            timer.invalidate();
        } else if (isEnter(key)) {
            if (!searching) {sendMessage();return;}
            searching=false;
            if (!draftModel.isEmpty()) {
                draftQuery=input.trimmed();input.clear();loadDrafts();return;
            }
            term=input.trimmed();
            input.clear();
            variants.clear();
            data.rows[Discover].clear();
            cursor[Discover]=0;
            if (!term.isEmpty()) submit({{"op","search"},{"query",term},{"images",imageSearch},{"proxy",route()}});
        } else if (key==127 || key==8) {
            QTextBoundaryFinder f(QTextBoundaryFinder::Grapheme,input);
            f.toEnd();
            if (!input.isEmpty()) input.truncate(f.toPreviousBoundary());
        } else if (key==21) input.clear();
        else if (input.size()<(searching?256:32768)) {
            if (key>=32 && key<127) input+=QChar(key);
            if (key>=0x10000) input+=QChar::fromUcs4(key-0x10000);
        }
    }
    void choose(int key) {
        auto m=selected();
        auto id=identity(m);
        const bool enter=isEnter(key);
        if (key=='t' && (page==Overview || page==Instances)) {span=(span+1)%3;return;}
        if (page==Overview && (key=='x' || enter)) {
            const auto jobs=activeJobs();
            if (jobs.isEmpty()) return;
            if (key=='x' && jobs.size()==1) stopJob(jobs.first().toMap());
            else showJobs(jobs);
            return;
        }
        if (page==Discover) {
            if (key=='i') {
                imageSearch=!imageSearch;
                variants.clear();
                data.rows[Discover].clear();
                cursor[Discover]=0;
                notice=imageSearch?tr("Image search","搜索图片生成模型"):tr("Language search","搜索语言模型");
                if (!term.isEmpty()) submit({{"op","search"},{"query",term},{"images",imageSearch},{"proxy",route()}});
                return;
            }
            if (key=='/') { searching=true;input.clear();return; }
            if (id.isEmpty()) return;
            if (enter || ((key=='a' || key=='v') && variants.isEmpty()))
                submit({{"op","versions"},{"query",id},{"images",imageSearch},{"proxy",route()}});
            else if (key=='v') variant=(variant+1)%variants.size();
            else if (key=='a') {
                if (recommend>=0) variant=recommend;
                else notice=tr("No automatic match","无自动匹配版本");
            } else if (key=='d') downloadPlan();
            return;
        }
        if (page==Settings && enter && !id.isEmpty()) {
            if (id=="home") notice=tr("Set MODELISLE_HOME before launch","请在启动前设置 MODELISLE_HOME");
            else if (id=="model" || id=="toolSystem") {
                question=str(m,"title")+" → "+routeName(id=="model"?!data.modelSystem:!toolSystem());
                pending={{"op","setting"},{"id",id}};
            } else saveSetting(id);
            return;
        }
        if (page==Engines) {
            if (key=='u') {submit({{"op","tools"},{"proxy",route(true)}});return;}
            if (id.isEmpty() || (!enter && key!='b')) return;
            if (m.value("custom").toBool()) {notice=tr("Unmanaged installation","外部安装，无法替换");return;}
            bool image=m.value("imageTool").toBool();
            auto checked=image?m:latest.value(id).toMap();
            if (image && enter && !m.contains("version")) {notice=tr("U Check versions","按 U 检查版本");return;}
            if (enter && checked.isEmpty()) {
                submit({{"op","tool"},{"action","check"},{"id",id},{"proxy",route(true)}});
                return;
            }
            auto target=key=='b'?str(m,"backup",""):str(checked,"version","");
            if (target.isEmpty() || target==str(m,"current")) {notice=tr("No other version available","无可用版本");return;}
            auto verb=key=='b'?"rollback":str(m,"current","").isEmpty()?"install":"update";
            question=QString(verb)+"  "+str(m,"name")+"  "+str(m,"current")+" → "+target+"  "+routeName(toolSystem());
            pending={{"op","tool"},{"action",verb},{"id",id},{"proxy",route(true)},{"current",m.value("current").toString()},{"version",target}};
            if (image) {
                pending["op"]="image";
                pending["catalog"]=true;
                pending["action"]=key=='b'?"rollbackTool":"installTool";
            }
            return;
        }
        if (id.isEmpty()) return;
        if (page==Sessions) {
            if (enter) {
                for (const auto &v : data.rows[Instances]) {
                    auto instance=v.toMap();
                    if (Ipc::archiveKey(instance)==str(m,"model") && str(instance,"engine")==str(m,"engine")
                        && instance.value("state")=="ready") {openChat(instance,id);return;}
                }
                notice=tr("First start the matching model and engine","请先启动会话对应的模型及引擎");
            } else if (key=='x' || key=='z') {
                removal={};
                if (key=='x') removal.id=id;
                if (!History::planChatRemoval(removal) || removal.sessions.isEmpty()) {
                    notice=tr("Cannot review conversations","无法核对会话");return;
                }
                question=key=='x'?tr("Delete conversation · ","删除会话 · ")+str(m,"title"):
                    tr("Delete ALL workspace chats permanently · ","永久清空当前工作区全部会话 · ")+QString::number(removal.sessions.size());
                pending={{"op","erase"}};
            }
            return;
        }
        if (page==Instances && (key=='c' || enter)) {openChat(m);return;}
        if (page==Images && m.value("state")!="queued" && m.value("state")!="running") return;
        if (page==Models && key=='d' && !id.isEmpty() && !DraftFiles::engines().isEmpty()) {
            draftModel=id;
            draftEngine=engine.isEmpty()?Data::settings().value("defaultEngine").toString():engine;
            if (!Registry::find(draftEngine) || DraftFiles::format(draftEngine).isEmpty())
                draftEngine=idOf(DraftFiles::engines().first().toMap());
            draftQuery.clear();
            loadDrafts();
            return;
        }
        if (page==Models && (key=='s' || enter || key=='x' || key=='e')) {
            const auto jobs=activeJobs(id);
            if (!jobs.isEmpty()) {
                if (key=='x' && jobs.size()==1) stopJob(jobs.first().toMap());
                else showJobs(jobs);
                return;
            }
        }
        if (page==Models && key=='e' && !data.engines.isEmpty()) {
            engine=data.engines[(data.engines.indexOf(engine)+1)%data.engines.size()];
            return;
        }
        if (page==Models && (key=='s' || enter)) {
            if (engine.isEmpty()) { notice=tr("Install a supported engine first","请先安装支持后台运行的引擎"); return; }
            question=tr("Start via ","启动引擎 ")+engine;
            pending={{"op","start"},{"engine",engine},{"modelId",id},{"singleModel",true}};
        } else if (page==Instances && key=='l') {
            logId=id;
            filter=0;
            timer.invalidate();
            return;
        } else if (page==Instances && key=='x') {
            stopJob(m);
            return;
        } else if (page==Downloads && (key=='p' || key=='x')) {
            const bool resume=phase(m)=="paused" || phase(m)=="failed";
            question=key=='x'?tr("Cancel download","取消下载"):resume?tr("Resume download","继续下载"):tr("Pause download","暂停下载");
            pending={{"op","download"},{"action",key=='x'?"cancel":resume?"resume":"pause"},{"id",id}};
            if (m.value("imageTransfer").toBool()) {
                pending["op"]="image";
                pending["catalog"]=true;
                pending["verb"]=pending.value("action");
                pending["action"]="transfer";
            }
        } else if (page==Images && (key=='p' || key=='x')) {
            if (key=='p' && cursor[page]<=1) { notice=tr("Already running or next","正在运行或已在下一位"); return; }
            question=key=='x'?tr("Cancel image","取消生图"):tr("Move up next","移至下一位");
            pending={{"op","image"},{"action",key=='x'?"cancel":"promote"},{"id",id}};
        }
        if (!pending.isEmpty()) question+=" · "+id;
    }
    void poll() {
        if (busy && action.isFinished()) {
            const auto result=action.result();
            busy=false;
            dirty=true;
            if (result.contains("memoryConfirmation")) {
                pending=submitted;
                pending["memoryConfirmation"]=result.value("memoryConfirmation");
                memory=LaunchMemory::describe(result,chinese);
                question=LaunchMemory::risk(chinese);
                page=Models;
            } else if (result.contains("code") || !result.value("error").toString().isEmpty()) notice=LaunchMemory::describe(result,chinese);
            else if (submitted.value("op")=="draftSearch") {
                draftRows=result.value("items").toList();
                const auto formats=result.value("otherFormats").toStringList();
                notice=draftRows.isEmpty() && !formats.isEmpty()?
                       tr("Found ","找到 ")+formats.join(", ")+tr(", need ","，所选工具需要 ")+DraftFiles::format(draftEngine):
                       result.value("partial").toBool()?tr("Partial results","部分来源未能核实"):
                       tr("Candidates only. Check compatibility.","候选来源，请核对兼容性");
            } else if (submitted.value("action")=="updateDraft") {
                draftModel.clear();
                page=Downloads;
                notice=tr("Draft submitted","已提交草稿模型任务");
            }
            else if (submitted.value("op")=="image" && submitted.value("action")=="plan") {
                question=str(selected(),"repo")+" · "+bytes(result,"bytes")+" · "+routeName(data.modelSystem);
                pending={{"op","image"},{"action","pull"},{"id",idOf(result)},{"catalog",true},{"model",result},{"proxy",submitted.value("proxy")}};
            } else if (submitted.value("op")=="search") {
                data.rows[Discover]=result.value("items").toList();
                cursor[Discover]=0;
            } else if (submitted.value("op")=="versions") {
                variants=result.value("items").toList();
                recommend=result.value("index").toInt();
                variant=qMax(0,recommend);
            } else if (submitted.value("op")=="tools") {
                latest=result.value("updates").toMap();
                notice=str(result,"notice",tr("Checked","检查完成"));
            } else if (submitted.value("op")=="tool") {
                latest[idOf(result)]=result;
                notice=submitted.value("action")=="check"?tr("Enter to review installation","按 Enter 核对安装信息"):str(result,"directory");
            }
            else {
                notice=tr("Request accepted","操作已提交");
                if (submitted.value("action")=="pull") page=Downloads;
                if (result.contains("generation")) { page=Instances; focus=idOf(result); }
            }
            timer.invalidate();
        }
        if (!pending.isEmpty() || busy) return;
        if (fetching && refresh.isFinished()) {
            fetching=false;
            if (timer.isValid()) {
                update(refresh.result());
                if (!focus.isEmpty() && page==Instances) {
                    for (int i=0;i<data.rows[page].size();++i)
                        if (idOf(data.rows[page][i].toMap())==focus) cursor[page]=i;
                    focus.clear();
                }
            }
        }
        if (!fetching && (!timer.isValid() || (interval()>0 && timer.hasExpired(interval()*1000)))) {
            fetching=true;
            refresh=QtConcurrent::run(observe,logId,page);
            timer.start();
        }
    }
    int run() {
        QSize previous;
        settingsRows();
        while (!quit) {
            poll();
            const auto size=screen.size();
            if (dirty || previous!=size) {
                screen.draw(render(size));
                dirty=false;
                previous=size;
            }
            auto key=screen.key(searching || !chat.isEmpty());
            if (!key) continue;
            dirty=true;
            if (key==Terminal::Quit || key==3 || key==4) break;
            if (busy) {
                if (key==27 && submitted.value("op")=="draftSearch") {
                    busy=false;
                    draftKey(key);
                    continue;
                }
                if (key=='q' || key=='Q') break;
                continue;
            }
            if (!searching && chat.isEmpty() && (key=='q' || key=='Q')) break;
            if (size.width()<48 || size.height()<12) { pending.clear(); memory.clear(); continue; }
            if (!pending.isEmpty() || !logId.isEmpty() || !chat.isEmpty()) {
                if (key==Terminal::PageDown || key==Terminal::PageUp) {
                    int delta=key==Terminal::PageDown?1:-1;
                    scroll=qBound(0,scroll+delta*(pending.isEmpty()?-4:4),100000);
                    continue;
                }
            }
            if (searching || !chat.isEmpty()) {edit(key);continue;}
            if (!pending.isEmpty()) {
                if (isEnter(key)) {
                    if (pending.value("op")=="setting") saveSetting(idOf(pending));
                    else if (pending.value("op")=="erase") {
                        bool changed=false;
                        if (!History::eraseChats(removal,changed)) notice=tr("Delete failed","删除失败");
                        else notice=changed?tr("History changed. Review again.","会话已变化，请重新确认"):tr("Deleted","已删除");
                        timer.invalidate();
                    } else submit(pending);
                } else if (key==27) notice=tr("No change","已取消操作");
                else continue;
                pending.clear();
                scroll=0;
                memory.clear();
                continue;
            }
            if (!draftModel.isEmpty()) {draftKey(key);continue;}
            notice.clear();
            if (!logId.isEmpty()) {
                if (key=='f' || key=='F') {filter=(filter+1)%filters().size();scroll=0;}
                if (key==27 || key=='l' || key=='L') { logId.clear(); timer.invalidate(); }
                continue;
            }
            scroll=0;
            if (key=='?' || key==27) { help=key=='?' && !help; continue; }
            if (help) continue;
            if (key>='A' && key<='Z') key+='a'-'A';
            int previousPage=page; auto old=cursor[Discover];
            int &index=cursor[page];
            int limit=qMax(0,int(data.rows[page].size())-1);
            const int step=qMin(size.height(),100)-9;
            if (key>='0' && key<='8') page=(key-'0'+8)%Pages;
            else if (key==9 || key==Terminal::Right) page=(page+1)%Pages;
            else if (key==Terminal::Left) page=(page+Pages-1)%Pages;
            else if (key==Terminal::Up || key=='k') index=qMax(0,index-1);
            else if (key==Terminal::Down || key=='j') index=qMin(limit,index+1);
            else if (key==Terminal::Home) index=0;
            else if (key==Terminal::End) index=limit;
            else if (key==Terminal::PageUp) index=qMax(0,index-step);
            else if (key==Terminal::PageDown) index=qMin(limit,index+step);
            else if (key=='r') timer.invalidate();
            else choose(key);
            if (page==Sessions) loadPreview();
            if (old!=cursor[Discover]) variants.clear();
            if (previousPage!=page) timer.invalidate();
        }
        return 0;
    }
};
}

int tui(QStringList args) {
    const bool once=args==QStringList{"--once"};
    if (!args.isEmpty() && !once) fail(2,tr("Unexpected argument","参数无效"));
    if (once || json || bordered || !terminal() || !terminal(stdout) || qgetenv("TERM")=="dumb") {
        snapshot(observe());
        return 0;
    }
#ifdef Q_OS_MACOS
    // Keep the TLS plugin bound to this process's Qt frameworks, even when
    // an app upgrade replaces the bundle before the first HTTPS request.
    (void)QSslSocket::supportsSsl();
#endif
    return Dashboard().run();
}
}

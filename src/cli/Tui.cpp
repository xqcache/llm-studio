#include "Client.h"
#include "ModelNames.h"
#include "Terminal.h"
#include "daemon/Start.h"
#include "daemon/LaunchMemory.h"
#include "engine/LaunchProfile.h"
#include <QtConcurrent>
#include <array>

namespace Cli {
namespace {
enum Page { Models, Instances, Downloads, Images, Count };
const QStringList sections{"models","instances","downloads","images"};
struct Snapshot {
    std::array<List,Count> rows;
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

Snapshot observe(QString logId={}) {
    Snapshot s;
    try {
        const ModelNames names;
        for (const auto &m : models()) s.rows[Models]<<localSummary(m.toMap(),names);
        for (const auto &tool : Registry::tools)
            if (tool.background && LaunchProfile::installed(tool.id)) s.engines<<tool.id;
        const auto settings=readConfig("config/settings.json");
        auto preferred=s.engines.indexOf(settings.value("defaultEngine").toString());
        if (preferred>0) s.engines.move(preferred,0);

        const auto report=Ipc::call({{"op","observe"}});
        if (report.value("code")==4) {
            // Do not launch the daemon or resume a transfer just to display it.
            for (const auto &v : readConfig("config/downloads.json").value("pending").toList()) {
                const auto item=v.toMap();
                const auto model=item.value("model").toMap();
                s.rows[Downloads]<<Map{{"id",item.value("key")},{"phase","已暂停"},
                    {"name",model.value("id",item.value("key"))}};
            }
            return s;
        }
        if (report.contains("error")) { s.error=report.value("error").toString(); return s; }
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
        const auto images=Ipc::call({{"op","image"},{"action","watch"}});
        s.rows[Images]=images.value("items").toList();
        s.api=images.value("port").toInt();
        if (images.contains("error") && images.value("code")!=4) s.error=images.value("error").toString();
    } catch (const Failure &e) { s.error=e.message; }
    return s;
}

void snapshot(const Snapshot &s) {
    if (!s.error.isEmpty()) fail(1,s.error);
    List rows{Map{{"section","daemon"},{"name","modelisled"},{"state",s.pid?"running":"stopped"},
                  {"id",s.pid?QString::number(s.pid):QString()}}};
    for (int i=0;i<Count;++i) for (const auto &item : s.rows[i]) {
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

// Untrusted model names, prompts and server errors may contain terminal escapes.
QString fit(QString text,int width,bool pad=false) {
    static const QRegularExpression controls("[\\x00-\\x1f\\x7f-\\x9f\\x{2028}-\\x{202e}\\x{2066}-\\x{2069}]");
    text.replace(controls," ");
    QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme,text);
    int used=0;
    qsizetype pos=0;
    for (auto end=finder.toNextBoundary();end>=0;end=finder.toNextBoundary()) {
        int n=cells(QStringView(text).sliced(pos,end-pos));
        if (used+n>width || (used+n==width && end<text.size())) {
            text.truncate(pos);
            if (used<width) { text+="…"; ++used; }
            break;
        }
        used+=n;
        pos=end;
    }
    if (pad && width>used) text+=QString(width-used,' ');
    return text;
}

QString stateText(QString code) {
    if (!chinese) return code;
    static const QMap<QString,QString> labels{{"ready","就绪"},{"starting","启动中"},{"failed","失败"},
        {"stopping","停止中"},{"unauthorized","认证失败"},{"running","生成中"},{"queued","排队中"},
        {"paused","已暂停"},{"preparing","准备中"},{"downloading","下载中"},{"verifying","校验中"},{"installing","安装中"}};
    return labels.value(code,code);
}

QStringList columns(int page,const Map &row) {
    auto get=[&](const char *key){return row.value(key).toString();};
    switch (page) {
    case Models:
        return {get("name"),get("quant"),row.contains("bytes")?sizeText(row.value("bytes").toLongLong()):"-"};
    case Instances:
        return {get("model"),stateText(get("state")),get("engine")+" :"+get("port")};
    case Downloads:
        return {get("name"),stateText(phase(row)),percent(row)+" "+sizeText(row.value("speed").toLongLong())+"/s"};
    default:
        return {get("name"),stateText(get("state")),get("width")+" × "+get("height")};
    }
}

Map act(const Map &request) {
    auto op=request.value("op").toString();
    if (op=="start" || op=="download") {
        auto ready=Ipc::ensure(true);
        if (ready.contains("error")) return ready;
    }
    return Ipc::call(request);
}

struct Dashboard {
    Snapshot data;
    Terminal screen;
    int page=Models;
    std::array<int,Count> cursor{};
    QString engine,notice,question,logId;
    Map pending,submitted;
    QString memory;
    bool help=false,loading=true,busy=false,dirty=true;
    const bool color=!qEnvironmentVariableIsSet("NO_COLOR");
    bool fetching=false;
    QString focus;
    QFuture<Map> action;
    QFuture<Snapshot> refresh;
    QElapsedTimer timer;

    Map selected() const { return data.rows[page].value(cursor[page]).toMap(); }
    void update(Snapshot next) {
        for (int i=0;i<Count;++i) {
            const auto old=data.rows[i].value(cursor[i]).toMap();
            cursor[i]=qBound(0,cursor[i],qMax(0,int(next.rows[i].size())-1));
            if (old.isEmpty()) continue;
            for (int j=0;j<next.rows[i].size();++j) {
                auto row=next.rows[i][j].toMap();
                if (idOf(row)==idOf(old)) { cursor[i]=j; break; }
            }
        }
        data=std::move(next);
        if (!data.engines.contains(engine)) engine=data.engines.value(0);
        loading=false;
        dirty=true;
    }
    QString keys() const {
        switch (page) {
        case Models: return tr("S Start   E Engine","S 启动   E 切换引擎")+"  "+(engine.isEmpty()?tr("No engine","无已安装引擎"):engine);
        case Instances: return tr("C Chat   L Logs   X Stop","C 对话   L 日志   X 停止");
        case Downloads: return tr("P Pause / resume   X Cancel","P 暂停或继续   X 取消下载");
        default: return tr("P Move up next   X Cancel","P 提至下一张   X 取消生成");
        }
    }
    QStringList render(QSize size) const {
        const int w=qBound(1,size.width()-1,240),h=qBound(1,size.height(),100);
        QStringList lines;
        auto line=[&](QString text,const char *style=""){
            auto prefix=(*style && color) ? QString("\033[")+style+"m" : QString();
            lines<<prefix+fit(text,w);
        };
        if (w<47 || h<12) {
            line(tr("Resize to 48x12 · Q quit","请放大到 48×12 · Q 退出"));
            return lines;
        }
        auto status=loading ? tr("Connecting","正在读取") : data.pid ?
            QString("PID %1").arg(data.pid) : tr("Daemon stopped","后台未启动");
        if (data.gateway) status+="   API :"+QString::number(data.gateway);
        if (data.api) status+="   Images :"+QString::number(data.api);
        line(" ModelIsle   /   "+status,"1;36");
        const QStringList titles{tr("Models","模型"),tr("Instances","实例"),tr("Downloads","下载"),tr("Images","生图")};
        QString tabs;
        for (int i=0;i<Count;++i)
            tabs+=(page==i?"[":" ")+QString::number(i+1)+" "+titles[i]+(page==i?"]":" ")+(w>=60?"  ":"");
        line(tabs,"1");
        if (help) {
            line(tr(" Keyboard shortcuts"," 快捷键"),"36");
            line(tr(" 1-4 / Tab / Left / Right   Switch panel"," 1-4 / Tab / 左右   切换面板"));
            line(tr(" Up / Down / J / K          Select"," 上下 / J / K       选择"));
            line(tr(" PgUp / PgDn / Home / End   Jump"," PgUp / PgDn / Home / End   快速定位"));
            line(tr(" S Start    E Choose installed engine"," S 启动模型   E 切换已安装引擎"));
            line(tr(" C Chat     X Stop instance or cancel job"," C 对话       X 停止实例或取消任务"));
            line(tr(" P Pause / resume download or promote image"," P 暂停或继续下载，生图任务提至下一张"));
            line(tr(" R Refresh    ? Back    Q Quit"," R 刷新       ? 返回      Q 退出"));
            return lines;
        }
        if (!logId.isEmpty()) {
            line(" "+tr("Logs","日志")+"  "+logId+"    Esc "+tr("Back","返回"),"36");
            if (data.logId!=logId) line(tr(" Loading…"," 读取中…"));
            else for (int i=qMax(0,int(data.logs.size())-h+3);i<data.logs.size();++i)
                line(" "+data.logs[i]);
            return lines;
        }
        const auto &items=data.rows[page];
        int at=cursor[page],capacity=h-9;
        int first=qMin(qMax(0,at-capacity/2),qMax(0,int(items.size())-capacity));
        const int mid=w>=72?16:11,right=w>=72?22:15;
        auto row=[&](QString prefix,QStringList cols,const char *style){
            line(prefix+fit(cols[0],w-mid-right-5,true)+" "+fit(cols[1],mid,true)+" "+cols[2],style);
        };
        row("  ",{tr("Name","名称"),page==Models?tr("Quant","量化"):tr("State","状态"),
            QStringList{tr("Size","大小"),tr("Engine / Port","引擎 / 端口"),tr("Progress","进度"),tr("Resolution","分辨率")}[page]},"36");
        if (items.isEmpty()) line(loading?tr("  Loading…","  读取中…"):tr("  No entries","  暂无记录"),"2");
        for (int i=first;i<items.size() && i<first+capacity;++i)
            row(at==i?"> ":"  ",columns(page,items[i].toMap()),at==i?"7":"");
        while (lines.size()<h-6) lines<<"";
        auto m=selected();
        line(QString(" %1 / %2  ").arg(items.isEmpty()?0:at+1).arg(items.size())+QString(w,'-'),"2");
        line(m.isEmpty()?"":" ID  "+idOf(m));
        QString detail;
        if (!m.isEmpty()) {
            if (page==Models) detail=m["cliAlias"].toString()+"   "+m["repo"].toString();
            if (page==Instances) detail=QString("ctx %1   %2 tok/s   %3").arg(m["context"].toString(),
                m.value("tokensPerSecond","-").toString(),m["vision"].toBool()?tr("Vision","视觉"):"");
            if (page==Downloads) detail=sizeText(m["done"].toLongLong())+" / "+sizeText(m["total"].toLongLong())+"   "+m["error"].toString();
            if (page==Images) detail=m["prompt"].toString();
        }
        line(" "+detail,"2");
        if (!memory.isEmpty()) line(" "+memory,"1;33");
        else line(" "+keys(),"36");
        if (!pending.isEmpty()) line(" [y/N] "+question,"1;33");
        else if (busy) line(tr(" Working…"," 正在执行…"),"33");
        else line(" "+(data.error.isEmpty()?notice:data.error),data.error.isEmpty()?"33":"31");
        line(tr(" Tab Switch  ↑↓ Select  R Refresh  ? Help  Q Quit"," Tab 切换   ↑↓ 选择   R 刷新   ? 帮助   Q 退出"),"1");
        return lines;
    }

    void choose(int key) {
        const auto m=selected();
        const auto id=idOf(m);
        if (id.isEmpty()) return;
        if (page==Models && key=='e' && !data.engines.isEmpty()) {
            engine=data.engines[(data.engines.indexOf(engine)+1)%data.engines.size()];
            return;
        }
        if (page==Models && key=='s') {
            if (engine.isEmpty()) { notice=tr("Install a supported engine first","请先安装支持后台运行的引擎"); return; }
            question=tr("Start via ","启动引擎 ")+engine;
            pending={{"op","start"},{"engine",engine},{"modelId",id}};
        } else if (page==Instances && key=='l') {
            logId=id;
            timer.invalidate();
            return;
        } else if (page==Instances && key=='c') {
            if (m.value("state")!="ready") { notice=tr("Instance is not ready","实例尚未就绪"); return; }
            screen.leave();
            try { interactiveChat(m); }
            catch (const Failure &e) { notice=e.message; }
            screen.enter();
            timer.invalidate();
            return;
        } else if (page==Instances && key=='x') {
            question=tr("Stop instance","停止实例");
            pending={{"op","stop"},{"generation",m.value("generation")},{"id",id}};
        } else if (page==Downloads && (key=='p' || key=='x')) {
            const bool resume=phase(m)=="paused" || phase(m)=="failed";
            question=key=='x'?tr("Cancel download","取消下载"):resume?tr("Resume download","继续下载"):tr("Pause download","暂停下载");
            pending={{"op","download"},{"action",key=='x'?"cancel":resume?"resume":"pause"},{"id",id}};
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
            } else if (result.contains("code")) notice=LaunchMemory::describe(result,chinese);
            else {
                notice=tr("Request accepted","操作已提交");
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
        if (!fetching && (!timer.isValid() || timer.hasExpired(1500))) {
            fetching=true;
            refresh=QtConcurrent::run(observe,logId);
            timer.start();
        }
    }
    int run() {
        QSize previous;
        for (;;) {
            poll();
            const auto size=screen.size();
            if (dirty || previous!=size) {
                screen.draw(render(size));
                dirty=false;
                previous=size;
            }
            auto key=screen.key();
            if (!key) continue;
            dirty=true;
            if (key==Terminal::Quit || key==3 || key==4 || key=='q' || key=='Q') break;
            if (busy) continue;
            if (size.width()<48 || size.height()<12) { pending.clear(); memory.clear(); continue; }
            if (!pending.isEmpty()) {
                if (key=='y' || key=='Y') {
                    submitted=pending;
                    action=QtConcurrent::run(act,submitted);
                    busy=true;
                } else notice=tr("No change","已取消操作");
                pending.clear();
                memory.clear();
                continue;
            }
            notice.clear();
            if (!logId.isEmpty()) {
                if (key==27 || key=='l' || key=='L') { logId.clear(); timer.invalidate(); }
                continue;
            }
            if (key=='?' || key==27) { help=key=='?' && !help; continue; }
            if (help) continue;
            if (key>='A' && key<='Z') key+='a'-'A';
            int &index=cursor[page];
            int limit=qMax(0,int(data.rows[page].size())-1);
            const int step=qMin(size.height(),100)-9;
            if (key>='1' && key<='4') page=key-'1';
            else if (key==9 || key==Terminal::Right) page=(page+1)%Count;
            else if (key==Terminal::Left) page=(page+Count-1)%Count;
            else if (key==Terminal::Up || key=='k') index=qMax(0,index-1);
            else if (key==Terminal::Down || key=='j') index=qMin(limit,index+1);
            else if (key==Terminal::Home) index=0;
            else if (key==Terminal::End) index=limit;
            else if (key==Terminal::PageUp) index=qMax(0,index-step);
            else if (key==Terminal::PageDown) index=qMin(limit,index+step);
            else if (key=='r') timer.invalidate();
            else choose(key);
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
    return Dashboard().run();
}
}

#include "Routes.h"
#include "Client.h"
#include "ModelNames.h"
#include "core/History.h"
#include "daemon/Start.h"
#include "daemon/LaunchMemory.h"
#include "engine/LaunchProfile.h"
#include <QtNetwork>
#include <csignal>

namespace Cli {
namespace {
volatile std::sig_atomic_t canceled = 0;
void interrupt(int) { canceled = 1; }

Map checked(Map response) {
    if (response.contains("error")) fail(response["code"].toInt(),response["error"].toString());
    return response;
}
Map status() { return Ipc::call({{"op","status"}}); }

Map start(bool automatic) { return checked(Ipc::ensure(automatic)); }

void control(QString action) {
    Map response;
    if (action == "stop" || action == "restart") {
        response = Ipc::call({{"op","shutdown"}});
        if (response.value("code").toInt() != 4) {
            checked(response);
            for (int i=0;i<60 && QFileInfo::exists(path("run/llmsd.lock")); ++i) QThread::msleep(50);
        }
        response = {{"running",false}};
    }
    if (action == "start" || action == "restart") response = start(false);
    else if (action == "status") {
        response = status();
        if (response.value("code").toInt()==4) response = {{"running",false}};
        checked(response);
    } else if (action != "stop") fail(2,"daemon start|status|stop|restart");
    print(response,response["running"].toBool() ? "modelisled · PID "+response["pid"].toString() :
          tr("modelisled stopped","modelisled 已停止"));
}

Map instance(const QString &id) {
    const auto list = checked(status()).value("instances").toList();
    for (const auto &v : list) if (idOf(v.toMap())==id) return v.toMap();
    return {};
}

void stop(const QString &id) {
    checked(Ipc::call({{"op","stop"},{"id",id}}));
}

QString option(QStringList &args, QString flag, QString fallback = {}) {
    const auto i = args.indexOf(flag);
    if (i < 0) return fallback;
    if (i + 1 >= args.size()) fail(2,flag+" needs a value");
    args.removeAt(i);
    return args.takeAt(i);
}

void removeChats(QStringList args) {
    const auto action = args.takeFirst();
    const bool clear = action == "clear";
    const bool dry = args.removeAll("--dry-run") > 0;
    const bool yes = args.removeAll("--yes") > 0;
    if (clear ? !args.isEmpty() : (args.size()!=1 || args.first().trimmed().isEmpty() || args.first().startsWith('-')))
        fail(2, tr("Check the chat arguments.", "请检查会话参数。"));
    History::ChatRemoval plan;
    if (!clear) plan.id = args.first();
    if (!History::planChatRemoval(plan)) fail(1,tr("Cannot read chat history","读取会话历史失败"));
    if (!clear && plan.sessions.isEmpty()) fail(4,tr("No matching conversation","未找到指定会话"));
    const auto count = plan.sessions.size();
    Map report{{"count",count},{"dryRun",dry},{"removed",0}};
    if (plan.id) report["id"] = *plan.id;
    const auto description = clear
        ? tr("Clear all %1 saved chats in this workspace (desktop and CLI)?",
             "清空当前工作空间内桌面端和命令行保存的全部 %1 条会话？").arg(count)
        : tr("Delete conversation %1 and its messages?", "删除会话 %1 和全部消息？").arg(*plan.id);
    if (!count) return print(report,tr("No saved conversations","没有已保存的会话"));
    if (dry) return print(report,tr("Preview: ","预览：") + description);
    if (!yes) confirm(description + tr(" This cannot be undone.","此操作不可撤销。"));
    bool changed = false;
    if (!History::eraseChats(plan,changed)) fail(1,tr("Cannot delete chats","删除会话失败"));
    if (changed) fail(3,tr("Chats changed. Review and try again.","会话已变化，请重新检查后操作。"));
    report["removed"] = count;
    print(report,tr("Deleted %1 conversation(s)", "已删除 %1 条会话").arg(count));
}

void chat(const Map &info, QString prompt, bool temporary) {
    QJsonArray messages;
    auto &input = consoleInput();
    bool interactive = prompt.isEmpty() && terminal() && !json;
    QString session;
    const auto engine = info.value("engine").toString();
    const auto key = Ipc::archiveKey(info);
    if (!terminal()) {
        const auto piped = input.readAll();
        if (!piped.isEmpty()) prompt += (prompt.isEmpty()?QString():"\n")+piped;
    }
    if (!interactive && prompt.trimmed().isEmpty()) fail(2,"A prompt or stdin is required");
    do {
        if (interactive) {
            send(stderr,"> ");
            prompt = input.readLine();
            if (prompt.isNull() || prompt=="/exit") break;
            if (prompt=="/clear") { messages = {}; session.clear(); continue; }
            if (prompt.trimmed().isEmpty()) continue;
        }
        messages.append(QJsonObject{{"role","user"},{"content",prompt}});
        auto answer=streamReply(info,messages,[&](const QString &token){
            if (!json && !bordered) {
                // A response may contain terminal control sequences.
                static const QRegularExpression unsafe("[\\x00-\\x08\\x0b-\\x1f\\x7f-\\x9f]");
                send(stdout,interactive ? QString(token).remove(unsafe).toUtf8() : token.toUtf8());
            }
        },[]{return false;});
        if (json || bordered) print({{"model",info.value("model")},{"answer",answer}},{});
        else send(stdout,"\n");
        if (interactive && !temporary && !answer.isEmpty() &&
            !History::append(engine,key,session,prompt,answer,false))
            send(stderr, tr("Could not save chat.\n","无法保存对话。\n").toUtf8());
        messages.append(QJsonObject{{"role","assistant"},{"content",answer}});
    } while (interactive);
}
}

QString streamReply(const Map &info, const QJsonArray &messages,
                    const std::function<void(const QString &)> &emitToken,
                    const std::function<bool()> &abort) {
    const auto id = idOf(info);
    QNetworkAccessManager net;
    net.setProxy(QNetworkProxy::NoProxy);
    checked(Ipc::call({{"op","touch"},{"id",id},{"generation",info.value("generation")}}));
    QNetworkRequest req(QUrl("http://127.0.0.1:"+info.value("port").toString()+"/v1/chat/completions"));
    req.setHeader(QNetworkRequest::ContentTypeHeader,"application/json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    LaunchProfile::authorize(req,info);
    req.setTransferTimeout(120000);
    QJsonObject body{{"model",info.value("model").toString()},{"messages",messages},{"stream",true}};
    bool ok=false;
    const auto temperature=info.value("temperature").toDouble(&ok);
    if (ok) body["temperature"]=temperature;
    const int limit=qMin(info.value("replyLimit").toInt(),info.value("context").toInt());
    if (limit>0) body["max_tokens"]=limit;
    auto *r = net.post(req,QJsonDocument(body).toJson(QJsonDocument::Compact));
    QEventLoop loop;
    QString answer;
    bool complete = false;
    auto consume = [&] {
        while (r->canReadLine()) {
            auto line = r->readLine().trimmed();
            if (!line.startsWith("data:")) continue;
            auto data = line.mid(5).trimmed();
            if (data == "[DONE]") { complete = true; continue; }
            const auto a = QJsonDocument::fromJson(data).object()["choices"].toArray();
            if (a.isEmpty()) continue;
            const auto choice = a.first().toObject();
            const auto token = choice["delta"].toObject()["content"].toString();
            if (choice["finish_reason"].isString()) complete = true;
            answer += token;
            emitToken(token);
        }
    };
    QTimer timer;
    QObject::connect(&timer,&QTimer::timeout,&loop,[&]{ if (canceled || abort()) r->abort(); });
    timer.start(100);
    QTimer heartbeat;
    QObject::connect(&heartbeat,&QTimer::timeout,&loop,[&]{ Ipc::call({{"op","touch"},{"id",id}}); });
    heartbeat.start(15000);
    QObject::connect(r,&QNetworkReply::readyRead,&loop,consume);
    QObject::connect(r,&QNetworkReply::finished,&loop,&QEventLoop::quit);
    if (!r->isFinished()) loop.exec();
    consume();
    r->deleteLater();
    if (canceled) fail(130,"Canceled");
    if (r->error()) fail(1,r->errorString());
    if (!complete) fail(1,"Incomplete chat stream");
    return answer;
}

QString instanceLog(const QString &id) {
    static const QRegularExpression valid("^[a-f0-9]{16}$");
    if (!valid.match(id).hasMatch()) fail(2,"Invalid instance ID");
    QFile file(path("run/logs/"+id+".log"));
    if (!file.open(QIODevice::ReadOnly)) fail(4,tr("Log unavailable","日志不可用"));
    if (file.size()>32768) file.seek(file.size()-32768);
    return QString::fromUtf8(file.read(32768));
}

void interactiveChat(const Map &info) {
    canceled=0;
    auto previous=std::signal(SIGINT,interrupt);
    auto restore=qScopeGuard([&]{ std::signal(SIGINT,previous); });
    send(stderr,tr("Chat · /clear resets context · /exit returns to the dashboard\n",
                   "对话 · /clear 重置上下文 · /exit 返回面板\n").toUtf8());
    chat(info,{},false);
}

void ensureDaemon() { start(true); }

Map launchInstance(Map request, bool allowOverBudget) {
    auto reply=Ipc::call(request);
    if (reply.contains("memoryConfirmation")) {
        const auto warning=LaunchMemory::describe(reply,chinese);
        if (!allowOverBudget) {
            if (json || !terminal())
                fail(5,warning+tr(". Review before using --allow-over-budget.","。评估风险后可加 --allow-over-budget。"));
            confirm(warning+tr("\nKV cache needs extra RAM. Startup may stall or fail.",
                               "\n缓存还需要内存，可能卡顿或启动失败。"));
        } else if (!json) send(stderr,(warning+"\n").toUtf8());
        request["memoryConfirmation"]=reply.value("memoryConfirmation");
        reply=Ipc::call(request);
    }
    if (reply.contains("error")) fail(reply.value("code",1).toInt(),LaunchMemory::describe(reply,chinese));
    return reply;
}

int service(QStringList args) {
    const auto verb = args.takeFirst();
    if (verb=="gateway") {
        const auto action = args.isEmpty() ? QString() : args.takeFirst();
        const auto port = action=="start" ? option(args,"--port","11435").toInt() : 11435;
        if (!args.isEmpty() || port<1024 || port>65535 ||
            !QStringList{"start","status","stop"}.contains(action))
            fail(2,tr("Invalid or missing arguments.","参数有误或不完整。"));
        if (action=="start") ensureDaemon();
        auto result = Ipc::call({{"op","gateway"},{"action",action},{"port",port}});
        if (result.value("code").toInt()==4 && action!="start") result={{"running",false},{"port",0}};
        checked(result);
        print(result,result.value("running").toBool() ?
              "http://127.0.0.1:"+result.value("port").toString()+"/v1" : "Gateway stopped");
        return 0;
    }
    if (verb=="chat") {
        List rows;
        if (args.value(0)=="rm" || args.value(0)=="clear") {
            removeChats(args);
        } else if (args==QStringList{"list"}) {
            if (!History::recentChats(rows)) fail(1,"Cannot read chat history");
            table(rows,{"id","engine","model","updated","title"});
        } else if (args.size()==2 && args.first()=="show") {
            if (QFileInfo::exists(path("data/studio.db"))) rows = History::messages(args.last());
            if (rows.isEmpty()) fail(4,"No matching conversation");
            table(rows,{"role","content"});
        } else fail(2,tr("Invalid chat arguments","会话参数有误"));
        return 0;
    }
    if (verb=="daemon" && args.size()==1) { control(args.first()); return 0; }
    if ((verb=="ps" || verb=="status") && args.isEmpty()) {
        if (verb=="status") { control(verb); return 0; }
        auto current = status();
        if (current.value("code").toInt()!=4) checked(current);
        table(current["instances"].toList(),{"id","model","engine","port","context","state","outputTokens","tokensPerSecond","energyWh"});
        return 0;
    }
    if (verb=="logs" && args.size()==1) {
        const auto log=instanceLog(args.first());
        print({{"log",log}},log);
        return 0;
    }
    if (verb=="stop") {
        const bool all=args==QStringList{"--all"};
        const auto selector=all?ModelSelector{}:takeSelector(args);
        if (!all && !args.isEmpty()) fail(2,"Unexpected arguments");
        const auto key=selector.byAlias?idOf(ModelNames().resolve(models(),selector)):selector.text;
        const auto rows=checked(status()).value("instances").toList();
        List targets;
        for (const auto &v : rows) {
            const auto m=v.toMap();
            if (!all && !selector.byAlias && idOf(m)==key) { targets={v}; break; }
            if (all || m.value("modelId")==key || (!selector.byAlias && m.value("model")==key))
                targets<<v;
        }
        if (targets.isEmpty()) fail(4,tr("Instance not found","未找到实例"));
        if (targets.size()>1 && !all) fail(3,tr("Multiple instances. Use an instance ID from modelisle ps.",
                                                "存在多个实例，请使用 modelisle ps 中的实例 ID。"));
        QStringList ids;
        for (const auto &v : targets) {
            const auto m=v.toMap();
            checked(Ipc::call({{"op","stop"},{"id",idOf(m)},{"generation",m.value("generation")}}));
            ids<<idOf(m);
        }
        print({{"stopping",ids}},"Stopping "+ids.join(", "));
        return 0;
    }
    if (verb!="serve" && verb!="run") fail(2,tr("Invalid or missing arguments.","参数有误或不完整。"));
    const bool run = verb=="run";
    const bool allowOverBudget=args.removeAll("--allow-over-budget")>0;
    const bool temporary = run && args.removeAll("--temporary") > 0;
    const bool detached = !run && args.removeAll("-d")>0;
    const bool autoContext = !args.contains("--ctx");
    const bool singleModel = !run && autoContext && !args.contains("--engine");
    QString ctx = option(args,"--ctx","4096").toUpper();
    QStringList flags;
    QString quant;
    if (run) {
        const auto toolRoute = takeRoute(args,true,"--tool-proxy");
        flags << "--tool-proxy="+toolRoute << "--proxy="+takeRoute(args,false);
        for (const auto flag : {"--yes","--offline","--dry-run"})
            if (args.removeAll(flag)) flags << flag;
        if (args.contains("--quant")) {
            quant = option(args,"--quant");
            if (quant.isEmpty() || quant.startsWith('-')) fail(2,"--quant needs a value");
            flags << "--quant" << quant;
        }
    }
    const auto port = option(args,"--port","0");
    const auto engine = option(args,"--engine","llama");
    auto prompt = run ? option(args,"--prompt") : QString();
    const auto k = ctx.endsWith('K');
    bool ok = false;
    auto tokens = (k ? ctx.chopped(1) : ctx).toLongLong(&ok);
    if (!ok || tokens<=0 || tokens>1048576 || (k && tokens>1024) ||
        !QRegularExpression("^[0-9]{1,5}$").match(port).hasMatch()) fail(2,"Invalid context or port");
    if (k) tokens *= 1024;
    const auto selector = takeSelector(args);
    if (run && args.size()==1 && prompt.isNull() && !args.first().startsWith('-')) prompt = args.takeFirst();
    if (!args.isEmpty()) fail(2,"Unexpected arguments");
    if (run && json && prompt.isEmpty() && terminal() && !flags.contains("--dry-run")) fail(2,"Provide --prompt with --json");
    if (tokens < 512 || (port.toInt() && port.toInt()<1024) || port.toInt() > 65535) fail(2,"Invalid port or context");
    const bool file = !selector.byAlias && QFileInfo(selector.text).isFile();
    QString model = selector.text;
    bool registered = false;
    if (!file) {
        const auto selected = ModelNames().resolve(models(),selector,quant,run);
        registered = !selected.isEmpty();
        if (registered) model = idOf(selected);
    }
    if (registered && autoContext) tokens=LaunchProfile::context(LaunchProfile::saved(engine,model));
    if (run) {
        if (!terminal() && !flags.contains("--yes")) flags << "--non-interactive";
        int context = autoContext && !registered ? 0 : int(tokens);
        model = prepareRun(model,engine,flags,context,registered);
        if (flags.contains("--dry-run")) return 0;
        tokens = context;
    }
    start(true);
    Map req{{"op","start"},{"engine",engine},{"context",tokens},{"port",port.toInt()},{"temporary",run}};
    if (singleModel) req["singleModel"]=true;
    if (file) req["file"]=QFileInfo(model).absoluteFilePath();
    else {
        req["model"]=model;
        req["modelId"]=model;
    }
    auto info = launchInstance(req,allowOverBudget);
    auto id = idOf(info);
    std::signal(SIGINT,interrupt);
    std::signal(SIGTERM,interrupt);
    if (run) {
        QDeadlineTimer deadline(180000);
        while (info["state"]=="starting" && !deadline.hasExpired() && !canceled) {
            QThread::msleep(250);
            info = instance(id);
        }
        if (canceled) return 130;
        if (info["state"]!="ready") fail(1,"Model not ready. See modelisle logs "+id);
        chat(info,prompt,temporary);
    } else {
        print(info,(info["reused"].toBool()?tr("Reused ","已复用 "):QString())+id+"  http://127.0.0.1:"+info["port"].toString()+"/v1  "+info["state"].toString());
        if (detached || info["reused"].toBool()) return 0;
        while (!canceled) {
            QThread::msleep(500);
            auto state = instance(id);
            if (state.isEmpty() || state["state"]=="stopping") return 0;
            if (state["state"]=="unauthorized") fail(1,"Worker authentication failed");
            if (state["state"]=="failed") fail(1,"Engine exited. See modelisle logs "+id);
        }
        stop(id);
    }
    return 0;
}
}

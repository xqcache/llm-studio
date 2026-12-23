#include "Console.h"
#include "Client.h"
#include "daemon/Protocol.h"
#include <QtNetwork>
#include <csignal>
#ifdef Q_OS_WIN
#include <io.h>
#include <qt_windows.h>
#else
#include <unistd.h>
#endif

namespace Cli {
namespace {
volatile std::sig_atomic_t canceled = 0;
void interrupt(int) { canceled = 1; }

Map checked(Map response) {
    if (response.contains("error")) fail(response["code"].toInt(),response["error"].toString());
    return response;
}
Map status() { return Ipc::call({{"op","status"}}); }

Map start(bool automatic) {
    auto report = status();
    if (report.value("code").toInt() != 4) return checked(report);
    QString binary = QCoreApplication::applicationDirPath() + "/llmsd";
#ifdef Q_OS_WIN
    binary += ".exe";
#endif
    QProcess daemon;
    daemon.setProgram(binary);
    if (automatic) daemon.setArguments({"--auto"});
    daemon.setStandardInputFile(QProcess::nullDevice());
    daemon.setStandardOutputFile(QProcess::nullDevice());
    daemon.setStandardErrorFile(QProcess::nullDevice());
#ifdef Q_OS_WIN
    // A detached daemon must not retain inheritable handles to its caller's
    // redirected stdout/stderr. Pipeline readers otherwise never receive EOF.
    daemon.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) {
        a->inheritHandles = false;
        a->flags |= CREATE_NO_WINDOW;
        a->startupInfo->dwFlags &= ~STARTF_USESTDHANDLES;
    });
#endif
    if (!daemon.startDetached()) fail(1,"Cannot start llmsd");
    for (int i=0;i<60;++i) {
        QThread::msleep(50);
        report = status();
        if (report.value("code").toInt() != 4) return checked(report);
    }
    fail(1,"Daemon unavailable. Check workspace and IPC permissions.");
}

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
    print(response,response["running"].toBool() ? "llmsd · PID "+response["pid"].toString() :
          tr("llmsd stopped","llmsd 已停止"));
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

bool terminal() {
#ifdef Q_OS_WIN
    return _isatty(_fileno(stdin)) != 0;
#else
    return isatty(STDIN_FILENO);
#endif
}

void chat(const Map &info, QString prompt) {
    const auto id = idOf(info);
    QNetworkAccessManager net;
    net.setProxy(QNetworkProxy::NoProxy);
    QJsonArray messages;
    QTextStream input(stdin);
    input.setEncoding(QStringConverter::Utf8);
    bool interactive = prompt.isEmpty() && terminal() && !json;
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
            if (prompt=="/clear") { messages = {}; continue; }
            if (prompt.trimmed().isEmpty()) continue;
        }
        checked(Ipc::call({{"op","touch"},{"id",id}}));
        messages.append(QJsonObject{{"role","user"},{"content",prompt}});
        QNetworkRequest req(QUrl("http://127.0.0.1:"+info.value("port").toString()+"/v1/chat/completions"));
        req.setHeader(QNetworkRequest::ContentTypeHeader,"application/json");
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        req.setTransferTimeout(120000);
        auto *r = net.post(req,QJsonDocument(QJsonObject{{"model",info.value("model").toString()},
            {"messages",messages},{"stream",true}}).toJson(QJsonDocument::Compact));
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
                if (!json) send(stdout, token.toUtf8());
            }
        };
        QTimer timer;
        QObject::connect(&timer,&QTimer::timeout,&loop,[&]{ if (canceled) r->abort(); });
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
        if (json) print({{"model",info.value("model")},{"answer",answer}},{});
        else send(stdout,"\n");
        messages.append(QJsonObject{{"role","assistant"},{"content",answer}});
    } while (interactive);
}
}

void ensureDaemon() { start(true); }

int service(QStringList args) {
    const auto verb = args.takeFirst();
    if (verb=="daemon" && args.size()==1) { control(args.first()); return 0; }
    if ((verb=="ps" || verb=="status") && args.isEmpty()) {
        if (verb=="status") { control(verb); return 0; }
        auto current = status();
        if (current.value("code").toInt()!=4) checked(current);
        table(current["instances"].toList(),{"id","model","engine","port","context","state"});
        return 0;
    }
    if (verb=="logs" && args.size()==1 && QRegularExpression("^[a-f0-9]{16}$").match(args[0]).hasMatch()) {
        QFile f(path("run/logs/"+args.first()+".log"));
        if (!f.open(QIODevice::ReadOnly)) fail(4,"Log unavailable");
        if (f.size()>32768) f.seek(f.size()-32768);
        auto log = QString::fromUtf8(f.readAll());
        print({{"log",log}},log);
        return 0;
    }
    if (verb=="stop" && args.size()==1) {
        const auto rows = checked(status()).value("instances").toList();
        QStringList ids;
        for (const auto &v : rows) {
            auto m = v.toMap();
            if (args[0]=="--all" || args[0]==idOf(m) || args[0]==m["model"].toString()) ids << idOf(m);
        }
        if (ids.isEmpty()) fail(4,"Instance not found");
        if (ids.size()>1 && args[0]!="--all") fail(3,"Specify a unique instance ID");
        for (auto &id : ids) stop(id);
        print({{"stopping",ids}},"Stopping "+ids.join(", "));
        return 0;
    }
    if (verb!="serve" && verb!="run") fail(2,"llms --help");
    const bool run = verb=="run";
    const bool detached = !run && args.removeAll("-d")>0;
    const bool autoContext = !args.contains("--ctx");
    QString ctx = option(args,"--ctx","4096").toUpper();
    QStringList flags;
    if (run) {
        for (const auto flag : {"--yes","--direct","--proxy","--offline"})
            if (args.removeAll(flag)) flags << flag;
        if (flags.contains("--direct") && flags.contains("--proxy")) fail(2,"Conflicting routes");
        if (args.contains("--quant")) flags << "--quant" << option(args,"--quant");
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
    if (args.isEmpty() || args.first().startsWith('-')) fail(2,"Expected model ID or GGUF file");
    auto model = args.takeFirst();
    if (run && args.size()==1 && prompt.isNull() && !args.first().startsWith('-')) prompt = args.takeFirst();
    if (!args.isEmpty()) fail(2,"Unexpected arguments");
    if (run && json && prompt.isEmpty() && terminal()) fail(2,"Provide --prompt with --json");
    if (tokens < 512 || port.toInt() > 65535) fail(2,"Invalid port or context");
    if (run) {
        if (!terminal() && !flags.contains("--yes")) flags << "--non-interactive";
        int context = autoContext ? 0 : int(tokens);
        model = prepareRun(model,engine,flags,context);
        tokens = context;
    }
    start(true);
    Map req{{"op","start"},{"engine",engine},{"context",tokens},{"port",port.toInt()},{"temporary",run}};
    if (QFileInfo(model).isFile()) req["file"]=QFileInfo(model).absoluteFilePath();
    else req["model"]=model;
    auto info = checked(Ipc::call(req));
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
        if (info["state"]!="ready") fail(1,"Model not ready. See llms logs "+id);
        chat(info,prompt);
    } else {
        print(info,id+"  http://127.0.0.1:"+info["port"].toString()+"/v1  "+info["state"].toString());
        if (detached || info["reused"].toBool()) return 0;
        while (!canceled) {
            QThread::msleep(500);
            auto state = instance(id);
            if (state.isEmpty() || state["state"]=="stopping") return 0;
            if (state["state"]=="failed") fail(1,"Engine exited. See llms logs "+id);
        }
        stop(id);
    }
    return 0;
}
}

#include "Studio.h"
#include "LaunchProfile.h"
#include "monitor/Counters.h"
#include <QNetworkReply>
#include <qt_windows.h>

using namespace Data;

namespace {
// Read GPU 0 like the local worker. NVML is optional and ships with the NVIDIA driver.
class VideoMemory {
    struct Memory { quint64 total, free, used; };
    QLibrary lib;
    void *device = nullptr;
    using Query = int (*)(void *, Memory *);
    using Shutdown = int (*)();
    int cuda = 0;
    Query query = nullptr;
    Shutdown shutdown = nullptr;
  public:
    VideoMemory() {
        wchar_t dir[MAX_PATH];
        const auto len = GetSystemDirectoryW(dir, MAX_PATH);
        if (len == 0 || len >= MAX_PATH)
            return;
        lib.setFileName(QString::fromWCharArray(dir) + "/nvml.dll");
        auto init = reinterpret_cast<int (*)()>(lib.resolve("nvmlInit_v2"));
        auto get = reinterpret_cast<int (*)(unsigned, void **)>(lib.resolve("nvmlDeviceGetHandleByIndex_v2"));
        auto end = reinterpret_cast<Shutdown>(lib.resolve("nvmlShutdown"));
        if (init && get && end && init() == 0) {
            shutdown = end;
            auto version = reinterpret_cast<int (*)(int *)>(lib.resolve("nvmlSystemGetCudaDriverVersion_v2"));
            if (version && version(&cuda) != 0) cuda = 0;
            if (get(0, &device) == 0)
                query = reinterpret_cast<Query>(lib.resolve("nvmlDeviceGetMemoryInfo"));
        }
    }
    ~VideoMemory() {
        if (shutdown)
            shutdown();
    }
    void read(Map &out) const {
        Memory mem{};
        if (query && query(device, &mem) == 0) {
            out["cudaDriver"] = cuda;
            out["gpuTotal"] = mem.total;
            out["gpuFree"] = mem.free;
            out["gpuUsed"] = mem.used;
        }
    }
};
} // namespace

Studio::Studio(Library *lib) : library(lib) {
    local.setProxy(QNetworkProxy::NoProxy);
    viewSettings = read("config/interface.json");
    inference.backgroundPort = [this](int port) {
        for (const auto &entry : background.instances()) {
            const auto row=entry.toMap();
            if (row.value("port").toInt()==port && row.value("state")!="failed") return true;
        }
        return false;
    };

    connect(lib, &Library::changed, this, [this] {
        if (inference.canSelect())
            inference.reload();
        refresh();
    });
    connect(lib, &Library::message, this, &Studio::message);
    prefs = settings();
    selectLocal(prefs.value("active").toString());
    connect(&inference, &ChatSession::responseChanged, this, &Studio::stateChanged);
    connect(&inference, &LocalInference::changed, this, &Studio::syncLocal);
    connect(&inference, &LocalInference::launchFailed, this, &Studio::launchFailed);
    connect(&timer, &QTimer::timeout, this, &Studio::poll);
    refresh();
    syncLocal();
    poll();
    timer.start(1500);
}

QObject *Studio::chat() { return &inference; }
QString Studio::apiAddress() const { return inference.backend().api.toDisplayString(); }
QString Studio::visionStatus() const {
    if (!inference.backend().vision)
        return "配置为纯文本";
    if (inference.backend().textOnly())
        return "Atomic r5 的 Qwen4 仅支持文本";
    if (inference.visionRejected)
        return "当前引擎拒绝图片输入";
    if (inference.visionVerified)
        return "图片输入已验证";
    return inference.images ? "图片接口已报告，待实测" : "图片已配置，待服务确认";
}
bool Studio::canPower() const { return state == "off" || (inference.managed && !inference.stopping); }
bool Studio::canRestart() const { return inference.ready && inference.managed && !changing; }
bool Studio::canEditProfile() const {
    return !changing && !inference.generating();
}

QString Studio::chip() const {
    const auto cpu = qEnvironmentVariable("PROCESSOR_IDENTIFIER");
    const auto arch = QSysInfo::currentCpuArchitecture();
    return cpu.contains("AMD") ? "AMD · " + arch : cpu.contains("Intel") ? "Intel · " + arch : arch;
}

QString Studio::memory() const {
    MEMORYSTATUSEX memory{sizeof(MEMORYSTATUSEX)};
    if (!GlobalMemoryStatusEx(&memory))
        return "—";
    return QString::number(memory.ullTotalPhys / double(1ULL << 30), 'f', 1) + " GiB";
}

static Map profileOf(const LocalBackend &backend) {
    Map config{{"engine", backend.toolId()}, {"vision", backend.vision}, {"port", backend.api.port()},
              {"maxContext", QString::number(backend.context / 1024.) + "K"}, {"modelId", backend.model},
              {"apiBase", backend.api.toDisplayString()}, {"directory", backend.root}, {"mutablePort", backend.localAddress()},
              {"localWorker", backend.localWorker()}};
    config.insert(backend.parameters);
    return config;
}

int Studio::profileIndex(const QString &tool) const {
    const auto &active = inference.backend();
    for (int i = 0; i < inference.backends.size(); ++i) {
        const auto &b = inference.backends[i];
        if (b.tool == tool && (idOf(b.entry) == idOf(active.entry) ||
                               (b.entry.value("files").toList().isEmpty() && active.entry.value("files").toList().isEmpty())))
            return i;
    }
    return -1;
}

Map Studio::profiles() const {
    Map result;
    for (const auto &spec : Registry::tools) {
        const int index = profileIndex(spec.id);
        if (index >= 0)
            result[spec.id] = profileOf(inference.backends[index]);
    }
    return result;
}

void Studio::refresh() {
    prefs = settings();
    const auto &backend = inference.backend();
    current = library->find(idOf(backend.entry));
    engine = Registry::find(backend.toolId());
    config = profileOf(backend);
    emit changed();
}

void Studio::selectLocal(const QString &id) {
    const auto tool = prefs.value("activeTool", Registry::defaultTool().id).toString();
    int match = -1;
    for (int i = 0; i < inference.backends.size(); ++i) {
        const auto &candidate = inference.backends[i];
        if (candidate.tool != tool)
            continue;
        if (match == -1)
            match = i;
        if (idOf(candidate.entry) == id) {
            match = i;
            break;
        }
    }
    inference.select(match);
}

void Studio::chooseTool(QString tool) {
    if (tool == inference.backend().tool)
        return;
    if (!inference.canSelect() || changing) {
        emit message("请先停止当前服务或结束生成");
        return;
    }
    for (int i = 0; i < inference.backends.size(); ++i) {
        const auto &candidate = inference.backends[i];
        if (candidate.tool != tool || candidate.entry.isEmpty() ||
            (idOf(candidate.entry) != idOf(current) && !candidate.entry.value("files").toList().isEmpty()))
            continue;
        Guard guard;
        auto next = settings();
        next["activeTool"] = tool;
        next["active"] = idOf(candidate.entry);
        if (!guard.locked || !write("config/settings.json", next)) {
            emit message("无法保存当前工具");
            return;
        }
        lastLogSize = -1;
        log.clear();
        emit logChanged();
        inference.select(i);
        refresh();
        return;
    }
    emit message("请先添加模型，或配置该工具的外部服务");
}

bool Studio::save(Map draft) { return saveProfile(std::move(draft), false); }

bool Studio::saveProfile(Map draft, bool launching) {
    const auto reject = [this, launching](const QString &reason) {
        if (launching)
            emit launchFailed(reason);
        else
            emit message(reason);
        return false;
    };
    Guard guard;
    const int index = profileIndex(draft.value("engine").toString());
    if (!guard.locked)
        return reject("配置文件正在使用，请稍后重试。");
    if (!canEditProfile())
        return reject("请先结束生成或等待服务操作完成。");
    if (index < 0 || (launching && index != inference.selected))
        return reject("当前工具的配置已变更，请在「推理工具」中确认选择。");
    const auto &backend = inference.backends[index];
    const bool active = index == inference.selected;
    if (launching && !backend.error.isEmpty())
        return reject(backend.error);
    const bool external = active && inference.ready && !inference.managed;
    if (external) {
        auto allowed = config;
        allowed["temperature"] = draft.value("temperature");
        allowed["replyLimit"] = draft.value("replyLimit");
        if (allowed != draft)
            return reject("已连接外部服务，仅可更改对话参数");
    }
    const auto model = draft.value("modelId").toString().trimmed();
    if (model.isEmpty() || model.size() > 256)
        return reject("请在「启动参数」的 " + backend.name + " 页签填写模型 ID（1–256 个字符）。");
    const int port = draft.value("port").toInt();
    if (backend.localAddress() && (port < 1024 || port > 65535))
        return reject("请在「启动参数」中填写 1024–65535 之间的本地端口。");
    bool ok = false;
    const auto ctx = draft.value("maxContext").toString().chopped(1).toDouble(&ok);
    const int minimum = backend.tool == "atomic" ? 8 : 2;
    if (!ok || !qIsFinite(ctx) || ctx < minimum || ctx > 512)
        return reject(backend.name + " 的上下文上限应为 " + QString::number(minimum) + "K–512K，请在「启动参数」中修改。");
    if (draft.value("flash") == "off" && draft.value("kvType") != "f16")
        return reject("使用量化 KV 缓存时请启用 Flash Attention 或选择自动。");
    if (launching) {
        // Validate the draft before saving or stopping a running worker.
        auto candidate = backend;
        candidate.model = model;
        candidate.vision = draft.value("vision").toBool();
        if (const auto problem = candidate.launchProblem(); !problem.isEmpty())
            return reject(problem);
    }
    if (draft == profileOf(backend) && !(launching && backend.localWorker() && background.available() && engine && engine->background))
        return true;
    if (!backend.saveProfile(qRound(ctx * 1024), draft))
        return reject("无法保存启动配置，请检查 config/windows-inference.json 和目录写入权限。");
    if (!active) {
        // Refresh only the edited profile, keeping the running worker and probes intact.
        for (const auto &saved : LocalBackend::configured()) {
            if (saved.id == backend.id) {
                inference.backends[index] = saved;
                break;
            }
        }
        emit changed();
    } else if (external) {
        auto &parameters = inference.backends[inference.selected].parameters;
        parameters["temperature"] = draft.value("temperature");
        parameters["replyLimit"] = draft.value("replyLimit");
        inference.chatParameters = parameters;
        refresh();
    } else if (inference.managed)
        reconfigure = true;
    else {
        inference.reload();
        refresh();
    }
    return true;
}

void Studio::launch(Map draft) {
    if (!saveProfile(draft, true))
        return;
    const auto &backend = inference.backend();
    if (state=="off" && !inference.managed && !inference.ready && engine && engine->background &&
        backend.localWorker() && background.available() && QFileInfo(backend.modelDir)==QFileInfo(path("models")) &&
        QFileInfo(backend.root)==QFileInfo(path(engine->directory()))) {
        for (const auto &entry : read("config/models.json").value("models").toList()) {
            if (idOf(entry.toMap())!=idOf(backend.entry)) continue;
            background.serve(idOf(backend.entry),engine->id,LaunchProfile::context(draft));
            return;
        }
    }
    if (inference.managed) {
        restart = true;
        if (!inference.stop()) {
            restart = false;
            emit launchFailed("无法联系受管进程，请查看运行日志");
        }
    } else
        inference.launch();
}

void Studio::stop() {
    if (!inference.stop())
        emit message("无法联系受管进程，请查看运行日志");
}

void Studio::choose(QString id) {
    if (changing || inference.generating() || idOf(current) == id)
        return;
    if (id.isEmpty() || std::none_of(inference.backends.cbegin(), inference.backends.cend(),
                                     [&](const auto &b) { return idOf(b.entry) == id; })) {
        emit message("当前 Windows 后端仅接入已配置的模型");
        return;
    }
    if (std::none_of(inference.backends.cbegin(), inference.backends.cend(), [&](const auto &b) {
            return b.tool == inference.backend().tool && idOf(b.entry) == id;
        })) {
        emit message("此模型属于其他工具，请在「推理工具」中选择工具");
        return;
    }
    if (isXiaomiOcr(library->find(id)) && (inference.managed || inference.backend().tool != "llama")) {
        emit message(inference.managed ? "请等服务停止后再切换模型"
                                  : "此模型需要 llama.cpp，请先在「推理工具」中选择 llama.cpp");
        return;
    }
    if (inference.managed) {
        nextModel = id;
        restart = true;
        if (!inference.stop()) {
            nextModel.clear();
            restart = false;
            emit launchFailed("无法联系受管进程，请查看运行日志");
        }
        return;
    }
    Guard guard;
    auto next = settings();
    next["active"] = id;
    if (!guard.locked || !write("config/settings.json", next)) {
        emit message("无法保存当前模型");
        return;
    }
    selectLocal(id);
    lastLogSize = -1;
    log.clear();
    emit logChanged();
    points.clear();
    metrics.clear();
    emit sample();
    refresh();
}

void Studio::syncLocal() {
    const bool newlyReady = inference.ready && state != "running";
    changing = inference.stopping || inference.starting || inference.requested;
    const auto next = inference.stopping ? "stopping" : inference.ready ? "running" :
                      inference.starting || inference.requested ? "starting" : inference.managed ? "unavailable" : "off";
    report(next, inference.detail);
    if (newlyReady && !probe)
        collectLocalMetrics();
    if (!inference.managed && !changing && (restart || reconfigure || !nextModel.isEmpty())) {
        QTimer::singleShot(0, this, [this] {
            const auto id = std::exchange(nextModel, {});
            const bool start = std::exchange(restart, false);
            if (std::exchange(reconfigure, false))
                inference.reload();
            if (!id.isEmpty())
                choose(id);
            refresh();
            // The adapter probes before starting. It reuses a matching independent service.
            if (start)
                inference.launch();
        });
    }
}

void Studio::poll() {
    static VideoMemory video;
    Map snapshot;
    MEMORYSTATUSEX mem{sizeof(MEMORYSTATUSEX)};
    if (GlobalMemoryStatusEx(&mem)) {
        snapshot["ramTotal"] = mem.ullTotalPhys;
        snapshot["ramFree"] = mem.ullAvailPhys;
        snapshot["ramUsed"] = mem.ullTotalPhys - mem.ullAvailPhys;
    }
    video.read(snapshot);
    resources = snapshot;
    emit resourcesChanged();
    if (!engine)
        return;
    readLog();
    readCounters();
    auto record = inference.managed ? read("run/studio-windows/" + engine->id + ".json") : Map{};
    refreshEnergy(record);
    if (inference.ready && !probe && (!inference.backgroundPort || !inference.backgroundPort(inference.backend().api.port())))
        collectLocalMetrics();
    else if (state=="off") pollSharedMetrics();
}

void Studio::collectLocalMetrics() {
    const auto &b = inference.backend();
    auto url = b.health;
    url.setPath("/metrics");
    auto *reply = local.get(b.request(url, 2500));
    probe = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, index = inference.selected] {
        reply->deleteLater();
        probe.clear();
        if (index != inference.selected || !inference.ready)
            return;
        const auto body = reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray();
        const bool llama = inference.backend().tool == "llama";
        if (!inference.managed) {
            Counters::record(inference.backend().tool,"external-" + inference.backend().id,
                             llama ? Counters::llama(body) : Counters::control(body), false);
        }
        if (llama) {
            metrics["context"] = inference.backend().context;
            llamaMetrics(body);
            return;
        }
        const auto data = QJsonDocument::fromJson(body).object();
        const auto engine = data.value("engine").toObject();
        if (engine.value("model").toString().isEmpty() || reply->error() != QNetworkReply::NoError) {
            metrics.clear();
            emit sample();
            return;
        }
        const auto live = data.value("live").toObject().toVariantMap();
        const auto totals = data.value("totals").toObject().toVariantMap();
        const auto hw = data.value("hardware").toObject().toVariantMap();
        const auto requests = data.value("requests").toArray();
        const auto latest = requests.isEmpty() ? QJsonObject{} : requests.first().toObject();
        const auto decode = totals.value("decode_ms").toDouble();
        const auto decodeAverage = decode > 0 ? QVariant(totals.value("output_tokens").toDouble() * 1000 / decode)
                                             : QVariant();
        double readTokens = 0, readTime = 0;
        for (const auto &entry : requests) {
            const auto request = entry.toObject();
            if (request.value("prompt_read").isDouble() && request.value("prompt_ms").toDouble() > 0) {
                readTokens += request.value("prompt_read").toDouble();
                readTime += request.value("prompt_ms").toDouble();
            }
        }
        const auto prefillAverage = readTime > 0 ? QVariant(readTokens * 1000 / readTime) : QVariant();
        const auto speed = live.value("tok_s", 0.), prefill = live.value("prefill_tok_s_mean", 0.);
        qint64 sec = 0;
        if (const auto since = totals.value("since").toLongLong(); since > 0)
            sec = qMax<qint64>(0, QDateTime::currentSecsSinceEpoch() - since);
        uptime = QString("%1:%2:%3").arg(sec / 3600, 2, 10, QChar('0'))
                                      .arg(sec / 60 % 60, 2, 10, QChar('0'))
                                      .arg(sec % 60, 2, 10, QChar('0'));
        emit stateChanged();
        points.append({speed.toDouble(), prefill.toDouble()});
        if (points.size() > 2401)
            points.removeFirst();
        metrics = {{"speed", speed.isNull() ? QVariant(0.) : speed}, {"prefill", prefill.isNull() ? QVariant(0.) : prefill},
                   {"decoding", live.value("state") == "generating"}, {"prefilling", live.value("state") == "reading"},
                   {"average", decodeAverage}, {"averagePrefill", prefillAverage},
                   {"requests", totals.value("requests")}, {"promptTokens", totals.value("prompt_tokens")},
                   {"outputTokens", totals.value("output_tokens")}, {"context", engine.value("max_context").toInt()},
                   {"gpuUsed", hw.value("gpu_mem_used")}, {"gpuTotal", hw.value("gpu_mem_total")},
                   {"ramUsed", hw.value("ram_used")}, {"ramTotal", hw.value("ram_total")},
                   {"promptRead", live.value("prompt_read")}};
        if (latest.value("first_engine_token_s").isDouble())
            metrics["ttft"] = latest.value("first_engine_token_s").toDouble() * 1000;
        History::sample(inference.backend().tool,idOf(inference.backend().entry),metrics);
        emit sample();
    });
}

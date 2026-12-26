#include "LocalBackend.h"
#include "energy/WindowsMeter.h"
#include "core/Data.h"
#include "Registry.h"
#include "models/DraftFiles.h"
#include <QtCore>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTcpServer>
#include <qt_windows.h>

namespace {
QString absolute(const QString &value) { return QDir(LocalBackend::home()).absoluteFilePath(value); }

QVariantList localModels(const QString &root) {
    const auto folders = QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks;
    QVariantList result;
    // A repository may contain several projections shared by different weights.
    // Prefer the selection saved at installation over the scanner's default.
    QHash<QString, QVariantMap> registered;
    for (const auto &v : Data::read("config/models.json").value("models").toList()) {
        const auto m = v.toMap();
        registered.insert(Data::idOf(m), m);
    }
    for (const auto &author : QDir(root).entryList(folders)) {
        if (!Data::under(root, author) || author.startsWith('_'))
            continue;
        for (const auto &name : QDir(root + "/" + author).entryList(folders)) {
            const auto repo = author + "/" + name;
            if (!Data::safeRepo(repo) || !Data::under(root, repo))
                continue;
            const QDir dir(root + "/" + repo);
            QVariantList files;
            auto subdirs = dir.entryList(folders);
            subdirs.prepend(QString());
            for (const auto &sub : subdirs) {
                if (!sub.isEmpty() && !Data::under(dir.path(), sub))
                    continue;
                const QDir folder(dir.filePath(sub));
                for (const auto &file : folder.entryInfoList({"*.gguf"}, QDir::Files | QDir::NoSymLinks)) {
                    const auto rel = dir.relativeFilePath(file.filePath());
                    files << QVariantMap{{"rfilename", rel}, {"size", file.size()}};
                }
            }
            for (const auto &v : Data::localVariants(repo, files)) {
                const auto discovered = v.toMap();
                result << registered.value(Data::idOf(discovered), discovered);
            }
        }
    }
    return result;
}

// The first choice preserves the engine default unless Studio already set a value.
const QMap<QString, QStringList> choices{
    {"threads", {"auto", "2", "4", "6", "8", "12", "16", "20", "24", "32"}},
    {"vramReserve", {"1024", "512", "1536", "2048", "3072", "4096"}},
    {"expertRam", {"auto", "4096", "8192", "12288", "16384"}},
    {"promptBatch", {"auto", "128", "256", "512", "1024"}},
    {"draftMode", {"auto", "off"}},
    {"gpuLayers", {"auto", "0", "8", "16", "24", "32", "all"}},
    {"strataKv", {"int8", "fp16", "k8v4", "q4_0"}},
    {"kvType", {"f16", "q8_0", "q4_0"}},
    {"flash", {"auto", "on", "off"}},
    {"batch", {"2048", "256", "512", "1024", "4096"}},
    {"replyLimit", {"4096", "512", "1024", "2048", "8192", "16384"}},
    {"temperature", {"auto", "0", "0.2", "0.5", "0.7", "1.0"}}};

QStringList fields(const QString &tool) {
    QStringList keys{"replyLimit", "temperature"};
    if (tool == "atomic")
        keys << "threads" << "vramReserve" << "expertRam" << "promptBatch" << "draftMode";
    if (tool == "strata")
        keys << "vramReserve" << "strataKv";
    if (tool == "llama")
        keys << "threads" << "gpuLayers" << "kvType" << "flash" << "batch";
    return keys;
}

bool localCommand(const LocalBackend &backend, QProcess &process, QString &error) {
    const QDir engine(backend.root), models(backend.modelDir);
    const auto worker = backend.workerPath();
    const bool strata = backend.tool == "strata";
    const bool packaged = engine.exists("control/python/python.exe");
    const auto terminal = engine.filePath(packaged ? "control" : "bridge/terminal");
    const auto server = QDir(terminal).filePath("serve/server.py");
    const auto python = engine.filePath(packaged ? "control/python/python.exe" : ".venv/Scripts/python.exe");
    const auto output = LocalBackend::runtime() + "/" + backend.id + "-data";
    const auto tokenizer = output + "/tokenizer";
    const auto extractor = QDir(terminal).filePath("tools/strata_tokenizer.py");
    const auto reader = engine.filePath("strata-vision.exe");
    QString first, second, projector;
    for (const auto &v : backend.entry.value("files").toList()) {
        const auto file = v.toMap();
        const bool vision = file.value("role") == "vision";
        if (vision && !backend.vision)
            continue;
        const auto rel = file.value("path").toString();
        const QFileInfo info(models.filePath(rel));
        if (!Data::under(backend.modelDir, rel) || !info.isFile() || info.size() != file.value("size").toLongLong()) {
            error = "模型文件缺失或大小变化 " + rel;
            return false;
        }
        if (vision)
            projector = info.filePath();
        else if (first.isEmpty())
            first = info.filePath();
        else
            second = info.filePath();
    }
    if (first.isEmpty() || (backend.vision && projector.isEmpty())) {
        error = first.isEmpty() ? "缺少模型权重" : "已要求图片输入，但仓库内缺少 mmproj";
        return false;
    }
    if (backend.tool=="llama" && !DraftFiles::binding(backend.entry,"llama").isEmpty() &&
        DraftFiles::ggufPath(backend.entry).isEmpty()) {
        error = "DFlash2 GGUF 文件缺失或路径无效";
        return false;
    }
    const auto args = backend.workerArguments(first, projector);
    if (backend.tool == "llama") {
        process.setWorkingDirectory(backend.root);
        process.setProgram(worker);
        process.setArguments(args);
        return true;
    }
    QStringList files{worker, server, python, strata ? engine.filePath("control/setup.py") : extractor};
    if (backend.vision)
        files << reader;
    for (const auto &file : files)
        if (!QFileInfo(file).isFile()) {
            error = backend.name + " 缺少文件 " + file;
            return false;
        }
    if (!strata) {
        QProcess extract;
        extract.setProcessChannelMode(QProcess::MergedChannels);
        extract.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) { args->flags |= CREATE_NO_WINDOW; });
        extract.start(python, {"-B", extractor, "--gguf", first, "--out", output});
        if (!extract.waitForStarted() || !extract.waitForFinished(12000) ||
            extract.exitStatus() != QProcess::NormalExit || extract.exitCode() != 0 ||
            !QFileInfo::exists(tokenizer + "/tokenizer.json")) {
            if (extract.state() != QProcess::NotRunning) {
                extract.kill();
                extract.waitForFinished();
            }
            error = "无法从模型权重提取分词器：" + QString::fromUtf8(extract.readAll()).trimmed().right(350);
            return false;
        }
    }
    const auto port = backend.api.port();
    // Both Windows packages use Strata Control, with different worker formats.
    QJsonObject config{{"exe", worker}, {"cwd", backend.root}, {"tokenizer", tokenizer},
                       {"log", LocalBackend::home() + "/run/logs/" + backend.id + "-engine.log"},
                       {"model_name", backend.model}, {"backend", "cuda"}, {"host", "127.0.0.1"},
                       {"port", port}, {"parallel", 1}, {"lib_dirs", QJsonArray{}},
                       {"args", QJsonArray::fromStringList(args)}};
    if (strata)
        config["context"] = backend.context;
    if (backend.vision)
        config["vision"] = QJsonObject{{"exe", reader}, {"mmproj", projector}, {"model", first},
                                      {"gpu", false}, {"max_tokens", 512}, {"threads", 6}, {"elastic", true}};
    const auto path = LocalBackend::runtime() + "/" + backend.id + ".json";
    QSaveFile file(path);
    const auto bytes = QJsonDocument(config).toJson();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        error = "无法写入 " + backend.name + " 启动配置 " + path;
        return false;
    }
    process.setWorkingDirectory(terminal);
    process.setProgram(python);
    QStringList command{"-u", server, "--offline", "--engine", "strata", "--config", path,
                        "--host", "127.0.0.1", "--port", QString::number(port), "--no-api-key"};
    if (strata) {
        QFile script(":/scripts/windows-strata.py");
        if (!script.open(QIODevice::ReadOnly)) {
            error = "缺少 Strata 启动脚本";
            return false;
        }
        const auto cache = LocalBackend::home() + "/cache/strata/" + Data::idOf(backend.entry);
        command = QStringList{"-I", "-B", "-u", "-X", "utf8", "-c", QString::fromUtf8(script.readAll()),
                              first, second, cache, path, backend.parameters.value("strataKv").toString(),
                              backend.parameters.value("vramReserve").toString()} + command;
    }
    process.setArguments(command);
    return true;
}

}

QString LocalBackend::home() { return Data::home(); }

QString LocalBackend::runtime() { return home() + "/run/studio-windows"; }

QStringList LocalBackend::workerArguments(const QString &first, const QString &projector) const {
    auto value = [&](const QString &key) { return parameters.value(key).toString(); };
    QStringList args{"--model", first};
    if (tool == "llama") {
        args << "--host" << "127.0.0.1" << "--port" << QString::number(api.port()) << "--alias" << model
             << "--ctx-size" << QString::number(context) << "--parallel" << "1" << "--metrics"
             << "--gpu-layers" << value("gpuLayers") << "--flash-attn" << value("flash")
             << "--batch-size" << value("batch") << "--cache-type-k" << value("kvType")
             << "--cache-type-v" << value("kvType");
        if (!DraftFiles::binding(entry,"llama").isEmpty())
            args << "-md" << DraftFiles::ggufPath(entry) << "--spec-type" << "draft-dflash2";
        if (vision && Data::isXiaomiOcr(entry))
            args << "--image-min-tokens" << "1024";
        if (vision)
            args << "--mmproj" << projector;
        else
            args << "--no-mmproj";
    } else if (tool == "atomic") {
        args << "--max-context" << QString::number(context) << "--vram-reserve-mib" << value("vramReserve");
        if (value("expertRam") != "auto")
            args << "--ram-experts-mib" << value("expertRam");
        if (value("promptBatch") != "auto")
            args << "--prompt-batch" << value("promptBatch");
        if (value("draftMode") == "off")
            args << "--no-draft";
    } else
        return {};
    if (value("threads") != "auto")
        args << "--threads" << value("threads");
    return args;
}

bool LocalBackend::saveProfile(int tokens, const QVariantMap &draft) const {
    const int port = draft.value("port").toInt();
    const auto alias = draft.value("modelId").toString().trimmed();
    if (!error.isEmpty() || alias.isEmpty() || alias.size() > 256 || tokens < (toolId() == "atomic" ? 8192 : 2048) || tokens > 524288 ||
        (port != api.port() && (!localAddress() || port < 1024 || port > 65535)))
        return false;
    QFile existing(home() + "/config/windows-inference.json");
    QJsonObject config;
    if (existing.exists()) {
        if (!existing.open(QIODevice::ReadOnly))
            return false;
        const auto doc = QJsonDocument::fromJson(existing.readAll());
        if (!doc.isObject())
            return false;
        config = doc.object();
        existing.close();
    }
    auto item = config.value(id).toObject();
    item["context"] = tokens;
    item["vision"] = draft.value("vision").toBool();
    if (alias != model || (tool=="llama" && localWorker()))
        item["modelId"] = alias;
    for (const auto &key : fields(tool)) {
        const auto option = draft.value(key).toString();
        if (!choices.value(key).contains(option))
            return false;
        item[key] = option;
    }
    if (port != api.port()) {
        auto url = api;
        url.setPort(port);
        item["apiBase"] = url.toString();
    }
    config[id] = item;
    QSaveFile target(existing.fileName());
    const auto bytes = QJsonDocument(config).toJson();
    return target.open(QIODevice::WriteOnly) && target.write(bytes) == bytes.size() && target.commit();
}

QList<LocalBackend> LocalBackend::configured() {
    QFile file(home() + "/config/windows-inference.json");
    QJsonObject config;
    QString readError;
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly))
            readError = "无法读取 " + file.fileName();
        else {
            const auto doc = QJsonDocument::fromJson(file.readAll());
            if (!doc.isObject())
                readError = "Windows 推理配置不是有效的 JSON 对象";
            config = doc.object();
        }
    }
    QList<LocalBackend> result;
    const auto atomicDefaults = config.value("atomic").toObject();
    const auto root = absolute(atomicDefaults.value("models").toString(Data::settings().value("models").toString()));
    auto models = localModels(root);
    if (models.isEmpty())
        models << QVariantMap{}; // Explicit external services need no local weights.
    for (const auto &variant : models) {
        for (const auto &spec : Registry::tools) {
            LocalBackend b;
            b.tool = spec.id;
            b.entry = variant.toMap();
            const bool atomic = b.tool == "atomic";
            const bool llama = b.tool == "llama";
            const auto key = Data::idOf(b.entry);
            b.id = key.isEmpty() ? b.tool : atomic ? key : b.tool + "-" + key;
            b.name = spec.display;
            b.entry.remove("draft");
            const auto item = config.value(b.id);
            auto values = config.value(b.toolId()).toObject();
            if (models.size() > 1)
                values.remove("modelId");
            const auto overrides = item.toObject();
            for (auto it = overrides.begin(); it != overrides.end(); ++it)
                values[it.key()] = it.value();
            const auto defaultApi = atomic ? "http://127.0.0.1:8092/v1" :
                                    llama ? "http://127.0.0.1:9931/v1" : "http://127.0.0.1:8094/v1";
            b.api = QUrl(values.value("apiBase").toString(defaultApi), QUrl::StrictMode);
            while (b.api.path().endsWith('/'))
                b.api.setPath(b.api.path().chopped(1));
            b.health = b.api;
            b.health.setPath(values.value("healthPath").toString(llama ? "/props" : "/health"));
            QString stem;
            if (!b.entry.isEmpty()) {
                const auto first = b.entry.value("files").toList().first().toMap();
                stem = QFileInfo(first.value("path").toString()).completeBaseName().toLower();
                stem.remove(QRegularExpression(R"(-\d{5}-of-\d{5}$)"));
                if (b.entry.value("family").toString().isEmpty())
                    b.entry["family"] = b.entry.value("repo").toString().section('/', -1);
            }
            b.model = values.value("modelId").toString(stem);
            b.root = absolute(values.value("root").toString("engines/" + spec.pkg));
            b.modelDir = root;
            if (stem.isEmpty()) {
                b.entry.clear();
                if (!b.model.isEmpty())
                    b.entry = {{"id", "windows-" + b.id}, {"family", b.model}, {"repo", b.name + "/" + b.model},
                               {"quant", "API"}, {"files", QVariantList{}}};
            }
            if (!b.entry.isEmpty()) {
                b.entry["engine"] = b.toolId();
                b.entry["managedExternally"] = true;
            }
            const bool ocr = llama && Data::isXiaomiOcr(b.entry);
            b.context = values.value("context").toInt(ocr ? 8192 : 524288);
            b.vision = values.value("vision").toBool(stem.isEmpty() || b.entry.value("image").toBool());
            b.apiKey = qgetenv(atomic ? "LLM_STUDIO_ATOMIC_API_KEY" :
                                llama ? "LLM_STUDIO_LLAMA_API_KEY" : "LLM_STUDIO_STRATA_API_KEY");
            b.error = readError;
            for (const auto &key : fields(b.tool)) {
                const auto allowed = choices.value(key);
                const auto value = values.value(key).toVariant().toString();
                if (values.contains(key) && !allowed.contains(value))
                    b.error = "启动参数无效：" + key;
                b.parameters[key] = allowed.contains(value) ? value : allowed.first();
            }
            if (ocr && !values.contains("temperature"))
                b.parameters["temperature"] = "0";
            if (b.error.isEmpty() && b.entry.isEmpty() && !values.contains("modelId"))
                b.error = "未找到完整的本地模型，请添加模型或配置外部 API";
            if (b.error.isEmpty() &&
                ((config.contains(b.toolId()) && !config.value(b.toolId()).isObject()) ||
                 (!item.isUndefined() && !item.isObject()) ||
                 (values.contains("apiBase") && !values.value("apiBase").isString()) ||
                 (values.contains("context") && values.value("context").toInt(-1) == -1) ||
                 (values.contains("vision") && !values.value("vision").isBool()) ||
                 (values.contains("modelId") && !values.value("modelId").isString()) ||
                 (values.contains("healthPath") && !values.value("healthPath").isString()) ||
                 (values.contains("root") && !values.value("root").isString()) ||
                 (values.contains("models") && !values.value("models").isString()) ||
                 !b.api.isValid() || (b.api.scheme() != "http" && b.api.scheme() != "https") ||
                 b.api.host().isEmpty() || !b.api.userInfo().isEmpty() || b.api.hasQuery() || b.api.hasFragment() ||
                 !b.health.path().startsWith('/') || (b.tool != "strata" && b.model.trimmed().isEmpty()) ||
                 b.context < (atomic ? 8192 : 2048) || b.context > 524288))
                b.error = b.name + " 配置无效，请检查 config/windows-inference.json";
            result << b;
        }
    }
    return result;
}

bool LocalBackend::textOnly() const {
    if (toolId() != "atomic" || entry.value("family") != "Qwen4-35B-A3B")
        return false;
    QFile meta(root + "/studio-release.json");
    return meta.open(QIODevice::ReadOnly) &&
           QJsonDocument::fromJson(meta.readAll()).object().value("tag") == "atomic-v0.1.66-r5";
}

bool LocalBackend::localAddress() const {
    return api.scheme() == "http" && api.host() == "127.0.0.1" && api.port() >= 1024 &&
           api.path() == "/v1" && health.path() == (tool == "llama" ? "/props" : "/health");
}

bool LocalBackend::localWorker() const {
    return localAddress() && apiKey.isEmpty() && !entry.value("files").toList().isEmpty();
}

QString LocalBackend::workerPath() const {
    return QDir(root).filePath(tool == "llama" ? "llama-server.exe" : tool == "strata" ? "strata.exe" : "strata-poly.exe");
}

QString LocalBackend::launchProblem() const {
    if (!error.isEmpty())
        return error;
    if (model.trimmed().isEmpty())
        return "请在「启动参数」中填写 " + name + " 的模型 ID。";
    if (!localWorker())
        return "外部服务未连接，请检查 API 地址和服务状态。";
    if (!QFileInfo(workerPath()).isFile())
        return name + " 未安装或启动文件缺失。请在「推理工具」中安装，或检查路径：" + workerPath();
    if (Data::isXiaomiOcr(entry) && (tool != "llama" || !vision))
        return "小米 OCR 需要选择 llama.cpp 并开启图片输入";
    if (vision && textOnly())
        return "Atomic Engine r5 的 Qwen4 仅支持文本，当前已开启图片输入。\n\n如需看图，请在「推理工具」中选择支持图片的工具（如 Strata）。如只需要文本，请在「启动参数」的 Atomic Engine 页签关闭「配置图片输入」后重试。";
    if (vision && !entry.value("image").toBool())
        return "已开启图片输入，但当前模型缺少 mmproj。请补齐文件，或在「启动参数」中关闭「配置图片输入」。";
    if (tool == "strata") {
        if (entry.value("family") != "Qwen4-35B-A3B" || entry.value("parts").toInt() != 2)
            return "本地 Strata 需要 Qwen4-35B-A3B 双分片 GGUF";
        for (const auto &rel : {"control/python/python.exe", "control/serve/server.py", "control/setup.py"})
            if (!QFileInfo(QDir(root).filePath(rel)).isFile())
                return "Strata Control 不完整，请重新安装推理工具";
        if (vision && !QFileInfo(root + "/strata-vision.exe").isFile())
            return "已开启图片输入，但缺少 strata-vision.exe。请重新安装 Strata。";
    }
    return {};
}

bool LocalBackend::canLaunch() const {
    return launchProblem().isEmpty();
}

QString LocalBackend::log() const { return home() + "/run/logs/" + id + ".log"; }

QString LocalBackend::channel() const {
    const auto hash = QCryptographicHash::hash(QDir::cleanPath(home()).toLower().toUtf8(), QCryptographicHash::Sha256);
    return "llm-studio-" + id + "-" + QString::fromLatin1(hash.toHex().first(24));
}

QUrl LocalBackend::endpoint(const QString &resource) const {
    auto url = api;
    url.setPath(api.path() + "/" + resource);
    return url;
}

QNetworkRequest LocalBackend::request(const QUrl &url, int timeout) const {
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setTransferTimeout(timeout);
    if (!apiKey.isEmpty())
        req.setRawHeader("Authorization", "Bearer " + apiKey);
    return req;
}

int LocalBackend::supervise(const QString &id) {
    for (const auto &backend : configured()) {
        if (backend.id != id || !backend.canLaunch())
            continue;
        QLockFile lock(runtime() + "/" + backend.toolId() + ".lock");
        lock.setStaleLockTime(0);
        if (!lock.tryLock())
            return 2;
        const auto fail = [&](const QString &reason) {
            QFile out(backend.log());
            if (out.open(QIODevice::WriteOnly | QIODevice::Append))
                out.write(("\nModelIsle: " + reason + "\n").toUtf8());
        };
        QFile(backend.log()).resize(0);
        QTcpServer port;
        if (!port.listen(QHostAddress::LocalHost, quint16(backend.api.port()))) {
            fail("端口已被占用 " + backend.api.toDisplayString());
            return 2;
        }
        port.close();
        QProcess worker;
        QString error;
        if (!localCommand(backend, worker, error)) {
            fail(error);
            return 2;
        }
        QLocalServer control;
        control.setSocketOptions(QLocalServer::UserAccessOption);
        if (!control.listen(backend.channel())) {
            fail(control.errorString());
            return 2;
        }
        // Only this supervisor and its own descendants enter the job. Closing the UI leaves the job running.
        const HANDLE job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
            !AssignProcessToJobObject(job, GetCurrentProcess())) {
            fail("无法建立受管进程组，Windows 错误 " + QString::number(GetLastError()));
            if (job)
                CloseHandle(job);
            return 2;
        }
        QObject::connect(&control, &QLocalServer::newConnection, &control, [&] {
            while (auto *socket = control.nextPendingConnection()) {
                QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
                const auto command = [socket] {
                    if (socket->canReadLine() && socket->readLine() == "stop\n")
                        QCoreApplication::quit();
                };
                QObject::connect(socket, &QLocalSocket::readyRead, socket, command);
                command();
            }
        });
        worker.setProcessChannelMode(QProcess::MergedChannels);
        worker.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
            args->flags |= CREATE_NO_WINDOW;
        });
        worker.setStandardOutputFile(backend.log(), QIODevice::Append);
        QObject::connect(&worker, &QProcess::errorOccurred, &worker, [&](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) {
                fail(worker.errorString());
                QCoreApplication::quit();
            }
        });
        QObject::connect(&worker, &QProcess::finished, &worker, [&](int code, QProcess::ExitStatus status) {
            fail(QString("服务已退出，退出码 %1%2").arg(code).arg(status == QProcess::CrashExit ? "（异常）" : ""));
            QCoreApplication::quit();
        });
        // Queue startup so a synchronous FailedToStart can exit the event loop too.
        QTimer::singleShot(0, &worker, [&] { worker.start(); });
        {
            Energy::WindowsMeter meter(backend,job);
            QCoreApplication::exec();
        }
        control.close();
        lock.unlock();
        CloseHandle(job);
        return 0;
    }
    return 2;
}

#include "Pictures.h"
using namespace Data;

namespace {
struct Family {
    QString id, title, match, encoder, vae;
    int steps;
    double cfg;
    bool directory = true;
};
const QList<Family> families = {{"turbo", "Z-Image-Turbo", R"(z[._ -]?image[._ -]?turbo|(?:^|/)z[._ -]?image[._ -][^/]+/(?:[0-9a-f]{12}/)?zit[._ -])", "qwen[_-]?3[._ -]?4b",
                                 "ae\\.safetensors|flux.*vae", 9, 1},
                                {"qwen21", "Qwen-Image 2.1", R"(qwen[._ -]?image[._ -]?2[._]1(?!\d))",
                                 R"(^qwen3[-_]?vl[-_]8b[-_]instruct[-_.]q4_k_m\.gguf$)",
                                 R"(^qwen_image_2\.1_vae_bf16\.safetensors$)", 35, 6, false},
                                {"qwen2512", "Qwen-Image 2512", "qwen[._ -]?image[._ -]?2512",
                                 "qwen[_-]?2[._]?5.*vl.*7b", R"(^qwen[._ -]?image[._ -]?vae[._-])", 30, 4},
                                {"qwen", "Qwen-Image", "qwen[._ -]?image(?![._ -]?(edit|2\\.))",
                                 "qwen[_-]?2[._]?5.*vl.*7b", R"(^qwen[._ -]?image[._ -]?vae[._-])", 30, 4},
                                {"checkpoint", "单文件权重 / SDXL", "sdxl|stable.diffusion", {}, {}, 25, 6},
                                {"custom", "自定义分体权重", "^$", {}, {}, 25, 4}};
} // namespace
List Pictures::engines() const {
    List list;
    for (auto key : {QString("sd"), QString("mlx")}) {
        const bool mlx = key == "mlx";
#if !defined(Q_OS_MACOS) || !defined(Q_PROCESSOR_ARM_64)
        if (mlx)
            continue;
#endif
        List kinds;
        for (auto &f : families) {
            if (mlx && (f.encoder.isEmpty() || !f.directory))
                continue;
            kinds << Map{{"id", f.id},
                         {"name", f.title},
                         {"steps", f.steps},
                         {"cfg", f.cfg},
                         {"negative", f.id != "turbo"},
                         {"components", !mlx && !f.encoder.isEmpty()},
                         {"acceleration", f.id == "qwen2512"},
                         {"split", !mlx && f.id != "checkpoint"}};
        }
        auto dir = "engines/images/" + key;
        list << Map{{"id", key},
                    {"name", mlx ? "MFLUX" : "stable-diffusion.cpp"},
                    {"kinds", kinds},
                    {"directory", mlx},
                    {"backup", read(dir + ".old/version.json").value("version")},
                    {"notes", mlx ? "https://github.com/mflux-community/mflux/releases" :
                                    "https://github.com/leejet/stable-diffusion.cpp/releases"},
                    {"version", read(dir + "/version.json").value("version", "未安装")},
                    {"installed", QFileInfo(executable(key)).isExecutable()},
                    {"rollback", QFileInfo::exists(path(dir + ".old/version.json"))}};
    }
    return list;
}
QString Pictures::executable(QString engine) const {
    if (engine == "mlx") {
        auto rel = read("engines/images/mlx/version.json").value("python").toString();
        return rel.startsWith("runtimes/python/") && safe(rel) ? path(rel) : QString();
    }
    return path("engines/images/sd/sd-server")
#ifdef Q_OS_WIN
           + ".exe"
#endif
        ;
}
Map Pictures::componentRules(const QString &name) {
    if (name.trimmed().isEmpty()) return {};
    for (const auto &f : families) {
        if (name.contains(QRegularExpression(f.match, QRegularExpression::CaseInsensitiveOption)))
            return {{"kind", f.id}, {"encoder", f.encoder}, {"vae", f.vae}, {"directory", f.directory}};
    }
    return {};
}
// Explicit, version-specific component paths. Never guess by repository ordering or file size.
List Pictures::componentSources(const QString &kind) {
    auto source = [](QString role, QString repo, QString file, double gib) {
        return Map{{"role",role},{"title",role == "encoder" ? "文本编码器" : "VAE"},
                   {"repo",repo},{"file",file},{"gib",gib}};
    };
    if (kind == "qwen21")
        return {source("encoder","Qwen/Qwen3-VL-8B-Instruct-GGUF","Qwen3VL-8B-Instruct-Q4_K_M.gguf",4.7),
                source("vae","Comfy-Org/Qwen-Image-2.1","vae/qwen_image_2.1_vae_bf16.safetensors",.64)};
    if (kind == "turbo")
        return {source("encoder","Comfy-Org/Z-Image-Turbo","split_files/text_encoders/qwen_3_4b.safetensors",7.6),
                source("vae","Comfy-Org/Z-Image-Turbo","split_files/vae/ae.safetensors",.32)};
    if (kind == "qwen" || kind == "qwen2512")
        return {source("encoder","Comfy-Org/Qwen-Image","split_files/text_encoders/qwen_2.5_vl_7b.safetensors",15.6),
                source("vae","Comfy-Org/Qwen-Image","split_files/vae/qwen_image_vae.safetensors",.25)};
    return {};
}
QString Pictures::componentRole(const QString &relative) {
    static const QHash<QString, QString> paths = [] {
        QHash<QString, QString> result;
        for (const auto &f : families) {
            for (auto item : componentSources(f.id)) {
                const auto spec = item.toMap();
                result.insert(spec["repo"].toString() + "/" + spec["file"].toString(), spec["role"].toString());
            }
        }
        return result;
    }();
    const auto base = QFileInfo(relative).fileName().toLower();
    if (base.contains("mmproj")) return "projection";
    const bool managed = relative.startsWith("models/images/");
    const auto file = managed ? relative.section('/',5) : relative;
    if (managed) {
        const auto known = paths.value(relative.section('/',2,3) + "/" + file);
        if (!known.isEmpty()) return known;
    }
    const auto segments = file.toLower().split('/');
    for (const auto &part : segments) {
        if (part == "text_encoder" || part == "text_encoders" || part == "text_encoder_2") return "encoder";
        if (part == "vae") return "vae";
    }
    if (!managed) return {};
    // Also recognize components distributed at the root of a model repository.
    static const auto patterns = [] {
        QList<QPair<QRegularExpression, QString>> result;
        for (const auto &f : families) {
            if (f.encoder.isEmpty()) continue;
            result.append({QRegularExpression(f.encoder, QRegularExpression::CaseInsensitiveOption), "encoder"});
            result.append({QRegularExpression(f.vae, QRegularExpression::CaseInsensitiveOption), "vae"});
        }
        return result;
    }();
    for (const auto &[pattern, role] : patterns)
        if (base.contains(pattern)) return role;
    return {};
}
bool Pictures::usableComponent(QString file, QString role) const {
    if (file.isEmpty() || invalidComponents.contains(file) || !QFileInfo(resolve(file)).isFile()) return false;
    const auto detected = componentRole(file);
    return detected.isEmpty() || detected == role;
}
bool Pictures::selectable(QString file, QString role) const {
    // Other local imports remain available through the file picker.
    if (!file.startsWith("models/images/") || invalidComponents.contains(file)) return false;
    if (file.endsWith('/')) return role == "model";
    const auto detected = componentRole(file);
    if (!detected.isEmpty()) return detected == role;
    static const QRegularExpression auxiliary(R"((^|[/_. -])(lora|controlnet|adapter|lightning|clip|tokenizer|transformer)([/_. -]|$))",
                                               QRegularExpression::CaseInsensitiveOption);
    return role == "model" && !file.endsWith(".npz", Qt::CaseInsensitive) &&
           !file.section('/', 3).contains(auxiliary);
}
Map Pictures::suggest(QString name, QString engine, QString kind) const {
    if (kind.isEmpty()) {
        if (name.trimmed().isEmpty()) return {};
        // Ignore unrelated parent directories of manually imported weights.
        const auto resolved = resolve(name);
        const QFileInfo local(resolved.isEmpty() ? QString() : QDir::cleanPath(resolved));
        QString identity = name;
        if (QDir::isAbsolutePath(name) && local.exists()) identity = local.fileName();
        if (local.isDir()) {
            QFile index(QDir(local.filePath()).filePath("model_index.json"));
            if (index.open(QIODevice::ReadOnly) && index.size() <= 65536) {
                const auto metadata = QJsonDocument::fromJson(index.readAll()).object();
                identity += "/" + metadata["_name_or_path"].toString() + "/" + metadata["_class_name"].toString();
            }
        }
        kind = componentRules(identity).value("kind").toString();
        // A generic Lumina2 header alone does not identify a Turbo model.
        if (kind.isEmpty() && local.fileName().contains(QRegularExpression("^zit[_. -]", QRegularExpression::CaseInsensitiveOption))) {
            QFile gguf(local.filePath());
            if (gguf.open(QIODevice::ReadOnly)) {
                const auto header = gguf.read(4096);
                if (header.startsWith("GGUF") && header.contains("general.architecture") && header.contains("lumina2"))
                    kind = "turbo";
            }
        }
    }
    for (const auto &f : families) {
        if (kind != f.id) continue;
        if (engine == "mlx" && !f.directory) return {};
        Map m{{"kind", f.id}, {"steps", f.steps}, {"cfg", f.cfg}};
        if (engine == "sd" && !f.encoder.isEmpty()) {
            for (auto item : componentSources(f.id)) {
                const auto source = item.toMap();
                const auto key = source.value("role").toString();
                QStringList matches, preferred;
                QRegularExpression pattern(key == "encoder" ? f.encoder : f.vae,
                                           QRegularExpression::CaseInsensitiveOption);
                for (auto v : files) {
                    const auto file = v.toString();
                    if (!QFileInfo(file).fileName().contains(pattern) || !selectable(file, key)) continue;
                    matches << file;
                    if (file.startsWith("models/images/" + source.value("repo").toString() + "/") &&
                        file.section('/',5) == source.value("file").toString()) preferred << file;
                }
                if (preferred.size() == 1) m[key] = preferred.first();
                else if (matches.size() == 1) m[key] = matches.first();
            }
        }
        return m;
    }
    return {};
}
Map Pictures::automaticProfile(QString file) const {
    static const QRegularExpression shard(R"(-\d{5}-of-\d{5}\.)");
    if (!files.contains(file) || !selectable(file, "model") || file.contains(shard)) return {};
    const bool directory = file.endsWith('/');
    if (directory && !QDir(resolve(file) + "/transformer").exists()) return {};
    if (!directory && !QFileInfo(resolve(file)).isFile()) return {};
    for (const auto &value : engines()) {
        const auto tool = value.toMap();
        if (tool["directory"].toBool() != directory) continue;
        auto m = suggest(file, idOf(tool));
        if (m.isEmpty()) continue;
        m["model"] = file;
        m["engine"] = idOf(tool);
        const auto base = directory ? file.section('/', 3, 3) : QFileInfo(file).completeBaseName();
        QString title = base;
        QSet<QString> names;
        for (auto p : profiles) names.insert(p.toMap()["name"].toString());
        for (int i = 2; names.contains(title); ++i) title = base + QString(" (%1)").arg(i);
        m["name"] = title;
        return m;
    }
    return {};
}
bool Pictures::useLocal(QString file) {
    for (const auto &v : profiles)
        if (v.toMap().value("model") == file) return false;
    auto m = automaticProfile(file);
    if (m.isEmpty() || !validate(m).isEmpty()) return false;
    m["id"] = id();
    return saveProfile(m);
}
QString Pictures::validate(Map m) const {
    bool known = false;
    for (auto e : engines())
        if (idOf(e.toMap()) == m.value("engine"))
            for (auto k : e.toMap().value("kinds").toList())
                if (idOf(k.toMap()) == m.value("kind"))
                    known = true;
    if (!known)
        return "请选择兼容的生图配置";
    auto model = resolve(m.value("model").toString());
    if (m.value("engine") == "mlx") {
        if (!QFileInfo(model).isDir())
            return "请选择完整的 MFLUX 模型目录";
        for (auto dir : {"transformer", "text_encoder", "vae", "tokenizer"})
            if (!QDir(model + "/" + dir).exists())
                return "模型目录缺少组件 · " + QString(dir);
    } else {
        if (!QFileInfo(model).isFile() ||
            !model.contains(
                QRegularExpression("\\.(gguf|safetensors|sft)$", QRegularExpression::CaseInsensitiveOption)))
            return "请选择主模型文件";
        if (!componentRole(m.value("model").toString()).isEmpty())
            return "生图主模型不能使用组件文件，请重新选择主权重";
        if (m.value("kind") != "checkpoint") {
            QSet<QString> used{QFileInfo(model).canonicalFilePath()};
            for (QString key : {"encoder", "vae"}) {
                const auto file = m.value(key).toString();
                const auto label = key == "encoder" ? QString("文本编码器") : QString("VAE");
                const auto role = componentRole(file);
                if (role == "projection")
                    return label + "误用了视觉投影文件，请在配置中重新匹配组件";
                if (!role.isEmpty() && role != key)
                    return label + "的组件类型不匹配，请重新选择";
                const QFileInfo info(resolve(file));
                if (!info.isFile() || invalidComponents.contains(file))
                    return "请检查" + label + "文件是否存在且校验通过";
                if (used.contains(info.canonicalFilePath()))
                    return "主模型、文本编码器与 VAE 不能重复使用同一文件";
                used.insert(info.canonicalFilePath());
            }
        }
    }
    return {};
}
void Pictures::resetWorker() {
    ++revision;
    worker.disconnect(this);
    if (worker.state() != QProcess::NotRunning) {
        worker.kill();
        worker.waitForFinished();
    }
    if (worker.isOpen()) {
        worker.readAllStandardError();
        worker.readAllStandardOutput();
    }
    errors.clear();
    output.clear();
    residency.clear();
    if (!secret.isEmpty())
        QFile::remove(path("run/image-" + secret + ".png"));
}
void Pictures::run() {
    auto m = current.value("model").toMap();
    auto engine = m.value("engine").toString();
    bool mlx = engine == "mlx";
    Map desired = m;
    desired["lora"] = current.value("lora");
    desired["scale"] = current.value("scale");
    if (desired != residency || !loaded()) {
        resetWorker();
        secret = id();
        residency = desired;
        QStringList args;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("HF_HUB_OFFLINE", "1");
        env.insert("HF_HOME", path("cache/image-hf"));
        env.insert("PYTHONNOUSERSITE", "1");
        auto model = resolve(m.value("model").toString());
        if (mlx) {
            QFile script(":/scripts/image-worker.py");
            if (!script.open(QIODevice::ReadOnly)) {
                done({}, "缺少推理脚本");
                return;
            }
            args = {"-I", "-u", "-c", QString::fromUtf8(script.readAll()),
                    path("engines/images/mlx/packages")};
        } else {
            QTcpServer reserve;
            reserve.setProxy(QNetworkProxy::NoProxy);
            if (!reserve.listen(QHostAddress::LocalHost, 0)) {
                done({}, "无法分配生图端口");
                return;
            }
            port = reserve.serverPort();
            args = {"--listen-ip", "127.0.0.1", "--listen-port", QString::number(port), "--api-key", secret};
            if (m.value("kind") == "checkpoint")
                args << "-m" << model;
            else
                args << "--diffusion-model" << model << "--vae" << resolve(m.value("vae").toString())
                     << "--llm" << resolve(m.value("encoder").toString());
            if (!current.value("lora").toString().isEmpty())
                args << "--lora-model-dir" << QFileInfo(resolve(current["lora"].toString())).absolutePath();
        }
        worker.setProcessEnvironment(env);
        worker.setWorkingDirectory(QFileInfo(executable(engine)).absolutePath());
        connect(&worker, &QProcess::readyReadStandardError, this,
                [this] { errors = (errors + worker.readAllStandardError()).right(1000); });
        connect(&worker, &QProcess::readyReadStandardOutput, this, &Pictures::readOutput);
        connect(&worker, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart)
                done({}, "无法启动推理工具 · " + worker.errorString());
        });
        connect(&worker, &QProcess::finished, this, [this] {
            if (generating())
                done({}, "生图进程退出 · " + QString::fromUtf8(errors.right(300)));
            else {
                resetWorker();
                emit changed();
            }
        });
        worker.start(executable(engine), args);
    }
    if (!generating())
        return;
    if (!mlx) {
        request(360);
        return;
    }
    Map job = current;
    for (auto k : {"lora", "init"})
        job[k] = resolve(job.value(k).toString());
    job["path"] = resolve(m.value("model").toString());
    job["out"] = path("run/image-" + secret + ".png");
    worker.write(json(job) + "\n");
}
void Pictures::readOutput() {
    output += worker.readAllStandardOutput();
    while (output.contains('\n')) {
        int end = output.indexOf('\n');
        auto line = output.left(end).trimmed();
        output.remove(0, end + 1);
        if (line == "STUDIO_RESULT" && generating() && residency.value("engine") == "mlx") {
            auto file = path("run/image-" + secret + ".png");
            QImage image(file);
            QFile::remove(file);
            done(image);
            return;
        }
        errors = (errors + line).right(1000);
    }
    output = output.right(4096);
}
void Pictures::request(int attempts) {
    const int serial = revision;
    // A newly spawned worker may still be binding its port. Check the local
    // listener before submitting a non-idempotent POST, independent of how
    // the OS maps connection errors to QNetworkReply codes.
    if (attempts>0) {
        auto *probe = new QTcpSocket(this);
        probe->setProxy(QNetworkProxy::NoProxy);
        connect(probe,&QTcpSocket::connected,this,[this,probe,serial] {
            probe->disconnect(this);
            probe->deleteLater();
            if (serial==revision && generating()) request(0);
        });
        connect(probe,&QTcpSocket::errorOccurred,this,[this,probe,serial,attempts] {
            probe->disconnect(this);
            probe->deleteLater();
            if (serial!=revision || !generating()) return;
            if (attempts==1) {
                done({}, "生图服务未就绪 · " + probe->errorString());
                return;
            }
            QTimer::singleShot(500,this,[this,serial,attempts] {
                if (serial==revision && generating()) request(attempts-1);
            });
        });
        probe->connectToHost(QHostAddress::LocalHost,port);
        return;
    }
    bool edit = !current.value("init").toString().isEmpty();
    Map body;
    for (auto key : {"width", "height", "prompt", "steps", "seed"})
        body[key] = current.value(key);
    body["cfg_scale"] = current.value("cfg");
    body["negative_prompt"] = current.value("negative", "");
    body["sampler_name"] = "euler";
    if (edit) {
        QImage source(resolve(current.value("init").toString()));
        QByteArray bytes;
        QBuffer buf(&bytes);
        buf.open(QIODevice::WriteOnly);
        if (source.isNull() || !source
                                    .scaled(current["width"].toInt(), current["height"].toInt(),
                                            Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                    .save(&buf, "PNG")) {
            done({}, "无法读取参考图");
            return;
        }
        body["init_images"] = List{QString::fromLatin1(bytes.toBase64())};
        body["denoising_strength"] = current.value("strength", 0.65);
    }
    if (!current.value("lora").toString().isEmpty())
        body["lora"] = List{Map{{"path", QFileInfo(current["lora"].toString()).fileName()},
                                {"multiplier", current.value("scale", 1)}}};
    QNetworkRequest req{
        QUrl(QString("http://127.0.0.1:%1/sdapi/v1/").arg(port) + (edit ? "img2img" : "txt2img"))};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("Authorization", "Bearer " + secret.toLatin1());
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    auto reply = loopback.post(req, json(body));
    connect(reply, &QNetworkReply::finished, this, [this, serial, reply] {
        reply->deleteLater();
        if (serial != revision || !generating())
            return;
        auto response = reply->readAll();
        const auto result = QJsonDocument::fromJson(response).object();
        const auto images = result.value("images").toArray();
        if (reply->error() || images.isEmpty()) {
            auto detail = result.value("error").toString();
            if (detail.contains("cannot load component", Qt::CaseInsensitive)) {
                const auto model = current.value("model").toMap();
                for (QString key : {"encoder", "vae", "model"}) {
                    const auto file = QFileInfo(model.value(key).toString()).fileName();
                    if (file.isEmpty() || !detail.contains(file)) continue;
                    const QString label = key == "encoder" ? "文本编码器" : key == "vae" ? "VAE" : "主模型";
                    detail = label + "加载失败，请检查配置 · " + file;
                    break;
                }
            }
            if (detail.isEmpty()) detail = reply->error() ? reply->errorString() : QString("未收到图片");
            done({}, "引擎错误 · " + detail);
            return;
        }
        done(QImage::fromData(QByteArray::fromBase64(images.first().toString().toLatin1()), "PNG"));
    });
}

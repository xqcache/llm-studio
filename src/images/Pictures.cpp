#include "Pictures.h"
#include "network/ToolNetwork.h"
#include "core/History.h"
#include <QClipboard>
#include <QMimeData>
#include <QGuiApplication>
#include <QImageReader>
#include <QImageWriter>
#ifdef Q_OS_MACOS
#include <mach/mach.h>
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#endif
using namespace Data;

QString Pictures::id() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}
QByteArray Pictures::json(const QVariant &data) {
    return QJsonDocument::fromVariant(data).toJson(QJsonDocument::Compact);
}
bool Pictures::blocked() const {
    return parent() && parent()->property("movingHome").toBool();
}

Pictures::Pictures(QObject *host) : QObject(host) {
    queueClock.start();
    settings = read("config/pictures.json");
    profiles = settings.take("profiles").toList();
    records = History::pictures("image");
    presets = History::pictures("preset");
    loopback.setProxy(QNetworkProxy::NoProxy);
    idle.setSingleShot(true);
    timeout.setSingleShot(true);
    connect(&idle, &QTimer::timeout, this, &Pictures::release);
    connect(&timeout, &QTimer::timeout, this, [this] { done({}, "生成超时"); });
    connect(&api, &QTcpServer::newConnection, this, &Pictures::accept);
    connect(&sample, &QTimer::timeout, this, [this] {
        const auto now = elapsed.elapsed();
        const auto live = parent()->property("energy").toMap().value("live").toMap();
        if (live.contains("systemW")) {
            wh += live.value("systemW").toDouble() * (now - sampled) / 3600000.;
        }
        sampled = now;
        progress = QString("已用 %1 秒").arg(now / 1000);
        emit changed();
    });
#ifdef STUDIO_HEADLESS
    // The worker consumes explicit local profiles only. Never run discovery on startup.
    return;
#endif
    scan();
    bool directories = false;
    for (const auto &engine : engines())
        directories |= engine.toMap().value("directory").toBool();
    discovery.versions.configure(&Pictures::versionFiles);
    discovery.loadPicks(directories);
    connect(this, &Pictures::found, &discovery, &Discovery::syncResults);
    connect(&discovery, &Discovery::reset, this, [this] {
        ++queryRevision;
        searching = false;
        inspecting.clear();
        queryTerm.clear();
        queryStatus.clear();
        emit found();
        emit cardProgress();
    });
    connect(&discovery, &Discovery::loaded, this, &Pictures::found);
}
Pictures::~Pictures() {
    interrupt();
}
void Pictures::interrupt() {
    jobs.clear();
    current.clear();
    emit jobsChanged();
    sample.stop();
    timeout.stop();
    idle.stop();
    api.close();
    for (auto sock : api.findChildren<QTcpSocket *>()) {
        sock->disconnect(this);
        sock->abort();
    }
    clients.clear();
    resetWorker();
    installer.disconnect(this);
    if (installer.state() != QProcess::NotRunning) {
        installer.kill();
        installer.waitForFinished();
    }
    for (auto t : transfers)
        t->interruptForExit();
}
void Pictures::configure(Map options) {
    if (blocked())
        return;
    options["profiles"] = profiles;
    if (!write("config/pictures.json", options)) {
        emit message("无法保存图片配置");
        return;
    }
    options.remove("profiles");
    const bool idleChanged=settings.value("idle",5)!=options.value("idle",5);
    settings = options;
    if (shared() && loaded() && idleChanged) remote({{"action","reload"}});
    else if (!shared() && loaded() && jobs.isEmpty()) {
        idle.stop();
        const int minutes = settings.value("idle", 5).toInt();
        if (minutes >= 0)
            idle.start(minutes * 60000);
    }
    emit catalogChanged();
}
Map Pictures::profile(QString key) const {
    for (const auto &v : profiles)
        if (idOf(v.toMap()) == key)
            return v.toMap();
    return {};
}
QString Pictures::local(QUrl url) const {
    if (!url.isLocalFile())
        return {};
    auto file = url.toLocalFile();
    auto rel = QDir(home()).relativeFilePath(file);
    return rel.startsWith("models/") || rel.startsWith("outputs/") ? rel : file;
}
QString Pictures::resolve(QString file) const {
    if (file.isEmpty())
        return {};
    if (QDir::isAbsolutePath(file))
        return file;
    if (file.startsWith("models/") || file.startsWith("outputs/"))
        return path(file);
    return {};
}
bool Pictures::saveProfile(Map m) {
    return storeProfile(m, true);
}
bool Pictures::storeProfile(Map m, bool select) {
    if (blocked())
        return false;
    auto name = m.value("name").toString().trimmed();
    auto key = idOf(m);
    if (name.isEmpty() || key.isEmpty()) {
        emit message("请填写名称并选择模型");
        return false;
    }
    if (!m.value("remove").toBool()) {
        for (auto v : profiles)
            if (v.toMap().value("name") == name && idOf(v.toMap()) != key) {
                emit message("配置名称已经存在，请使用其他名称");
                return false;
            }
        m["name"] = name;
        auto error = validate(m);
        if (!error.isEmpty()) {
            emit message(error);
            return false;
        }
    }
    List updated;
    for (auto v : profiles)
        if (idOf(v.toMap()) != key)
            updated << v;
    if (!m.value("remove").toBool()) {
        if (select) updated.prepend(m);
        else updated.append(m);
    }
    auto old = profiles;
    profiles = updated;
    auto options = settings;
    if (select || profile(settings.value("selected").toString()).isEmpty())
        options["selected"] = updated.isEmpty() ? QString() : idOf(updated.first().toMap());
    options["profiles"] = profiles;
    if (!write("config/pictures.json", options)) {
        profiles = old;
        emit message("配置写入失败");
        return false;
    }
    options.remove("profiles");
    settings = options;
    emit catalogChanged();
    return true;
}
QString Pictures::estimate(double bytes) const {
    if (bytes <= 0)
        return "兼容性未知";
    double available = 0;
#ifdef Q_OS_MACOS
    mach_port_t host = mach_host_self();
    vm_statistics64_data_t stats{};
    mach_msg_type_number_t n = HOST_VM_INFO64_COUNT;
    if (host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&stats), &n) == KERN_SUCCESS)
        available = double(stats.free_count + stats.inactive_count) * vm_kernel_page_size;
    mach_port_deallocate(mach_task_self(), host);
#elif defined(Q_OS_WIN)
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem))
        available = double(mem.ullAvailPhys);
    auto gpu = parent()->property("resources").toMap().value("gpuFree").toDouble();
    if (gpu > 0)
        available = qMin(available, gpu);
#elif defined(Q_OS_LINUX)
    QFile memory("/proc/meminfo");
    if (memory.open(QIODevice::ReadOnly)) {
        const auto lines=memory.readAll().split('\n');
        for (const auto &line : lines)
            if (line.startsWith("MemAvailable:")) available=line.simplified().split(' ').value(1).toDouble()*1024;
    }
#endif
    if (available <= 0)
        return "兼容性未知";
    return bytes > available ? "当前可用内存不足" : bytes * 1.4 > available ? "内存压力较大" : "内存估算适合";
}
QString Pictures::warning(Map job) const {
    auto m = profile(job.value("profile").toString());
    double bytes = 0;
    for (auto key : {"model", "vae", "encoder", "lora"}) {
        const auto file = resolve((QString(key) == "lora" ? job : m).value(key).toString());
        if (file.isEmpty())
            continue;
        if (QFileInfo(file).isDir()) {
            QDirIterator it(file, {"*.safetensors", "*.gguf", "*.npz"}, QDir::Files,
                            QDirIterator::Subdirectories);
            while (it.hasNext())
                bytes += it.nextFileInfo().size();
        } else
            bytes += QFileInfo(file).size();
    }
    auto risk = estimate(bytes + 2. * 1024 * job.value("width").toInt() * job.value("height").toInt());
    return risk == "内存估算适合" ? QString() : risk;
}
bool Pictures::submit(Map job, int count) {
    if (!installation.isEmpty()) {
        emit message("正在安装推理工具");
        return false;
    }
    if (blocked() || count < 1 || count > 8 || jobs.size() + count > 32) {
        emit message("队列已满或数量无效");
        return false;
    }
    auto m = profile(job.value("profile").toString());
    auto error = validate(m);
    if (!error.isEmpty()) {
        emit message(error);
        return false;
    }
    auto engine = m.value("engine").toString();
    if (!QFileInfo(executable(engine)).isExecutable()) {
        emit message("请先在推理工具中安装对应引擎");
        return false;
    }
    auto prompt = job.value("prompt").toString().trimmed();
    if (job.value("negative").toString().contains("sd_cpp_extra_args", Qt::CaseInsensitive) ||
        prompt.isEmpty() || prompt.size() > 8000 ||
        prompt.contains("sd_cpp_extra_args", Qt::CaseInsensitive)) {
        emit message("请输入有效提示词（最多 8000 字，不含引擎指令）");
        return false;
    }
    for (auto key : {"width", "height"}) {
        int dim = job.value(key).toInt();
        if (dim < 256 || dim > 2048 || dim % 16) {
            emit message("宽高需为 256 至 2048 之间的 16 的倍数");
            return false;
        }
    }
    for (auto key : {"init", "lora"}) {
        if (!job.value(key).toString().isEmpty() && !QFileInfo(resolve(job[key].toString())).isFile()) {
            emit message("参考图或 LoRA 文件不存在");
            return false;
        }
    }
    for (auto field : {"width", "height", "steps", "cfg", "scale", "strength", "seed"}) {
        if (job.contains(field) && !qIsFinite(job[field].toDouble())) {
            emit message("生成参数必须为数字");
            return false;
        }
    }
    auto seed = job.value("seed", -1).toLongLong();
    if (seed < -1 || seed > 2147483647 || job.value("steps").toInt() < 1 ||
        job.value("steps").toInt() > 150 || job.value("cfg").toDouble() < 0 ||
        job.value("cfg").toDouble() > 30 || job.value("strength").toDouble() < 0 ||
        job.value("strength").toDouble() > 1 || qAbs(job.value("scale").toDouble()) > 4) {
        emit message("请检查步数、引导系数、种子及强度范围");
        return false;
    }
    if (remote) return remote({{"action","submit"},{"job",job},{"count",count}});
    submittedIds.clear();
    job["queuedAt"] = queueTime();
    for (int i = 0; i < count; ++i) {
        job["model"] = m;
        job["seed"] = int((seed < 0 ? QRandomGenerator::global()->generate() : seed + i) & 0x7fffffff);
        if (!job.contains("client"))
            job["id"] = id();
        submittedIds << idOf(job);
        jobs << job;
    }
    emit jobsChanged();
    emit changed();
    next();
    return true;
}
void Pictures::next() {
    if (generating() || jobs.isEmpty() || blocked())
        return;
    idle.stop();
    current = jobs.first().toMap();
    current.remove("queuedAt");
    elapsed.start();
    wh = 0;
    sampled = 0;
    sample.start(1000);
    timeout.start(30 * 60 * 1000);
    progress = "已用 0 秒";
    status = "生成中";
    emit changed();
    run();
}
void Pictures::cancel(int row) {
    if (row < 0 || row >= jobs.size())
        return;
    if (remote) {
        remote({{"action","cancel"},{"id",idOf(jobs.at(row).toMap())}});
        return;
    }
    if (row == 0 && generating()) {
        done({}, "已取消");
        return;
    }
    const auto cancelled=jobs.takeAt(row).toMap();
    emit completed(cancelled,"已取消");
    auto sock = clients.take(idOf(cancelled));
    emit jobsChanged();
    if (sock)
        respond(sock, 409, {{"error", "cancelled"}});
    emit changed();
}
void Pictures::promote(int row) {
    if (row > 1 && row < jobs.size()) {
        if (remote) {
            remote({{"action","promote"},{"id",idOf(jobs.at(row).toMap())}});
            return;
        }
        jobs.move(row, 1);
        emit jobsChanged();
        emit changed();
    }
}
void Pictures::release() {
    if (remote) {
        remote({{"action","release"}});
        return;
    }
    if (!generating()) {
        idle.stop();
        resetWorker();
        emit changed();
    }
}
static QImage stripped(const QImage &image) {
    if (image.isNull())
        return {};
    auto rgb = image.convertToFormat(QImage::Format_RGBA8888);
    return QImage(rgb.constBits(), rgb.width(), rgb.height(), rgb.bytesPerLine(), rgb.format()).copy();
}
void Pictures::done(QImage image, QString error) {
    if (!generating())
        return;
    timeout.stop();
    sample.stop();
    auto job = current;
    auto key = idOf(job);
    auto sock = clients.take(key);
    job.remove("client");
    const auto temporaryReference=job.value("init").toString();
    if (references.isValid() && temporaryReference.startsWith(references.path() + "/"))
        job.remove("init");
    const double seconds = qMax<qint64>(1, elapsed.elapsed()) / 1000.;
    job["seconds"] = seconds;
    job["date"] = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
    if (wh > 0)
        job["wh"] = wh;
    auto dest = path("outputs/images/" + key + ".png");
    auto clean = stripped(image);
    if (error.isEmpty()) {
        job["resultWidth"] = clean.width();
        job["resultHeight"] = clean.height();
        QSaveFile out(dest);
        QImageWriter writer(&out, "png");
        Map meta = job;
        auto model = meta.take("model").toMap();
        meta["name"] = model.value("name");
        meta["engine"] = model.value("engine");
        meta.remove("init");
        meta.remove("lora");
        meta.remove("profile");
        writer.setText("ModelIsle", QString::fromLatin1(json(meta).toBase64()));
        if (!under(home(), "outputs/images/" + key + ".png") || clean.isNull() ||
            !QDir().mkpath(QFileInfo(dest).absolutePath()) || !out.open(QIODevice::WriteOnly) ||
            !writer.write(clean) || !out.commit())
            error = "保存 PNG 失败";
        else if (!History::picture("image", key, job))
            error = "已保存图片，图库索引写入失败";
        else {
            records.prepend(job);
            emit historyChanged();
        }
    }
    if (sock) {
        if (!error.isEmpty())
            respond(sock, 500, {{"error", "generation failed"}});
        else {
            QByteArray b;
            QBuffer buf(&b);
            buf.open(QIODevice::WriteOnly);
            clean.save(&buf, "PNG");
            respond(sock, 200,
                    {{"created", QDateTime::currentSecsSinceEpoch()},
                     {"data", List{Map{{"b64_json", QString::fromLatin1(b.toBase64())}}}}});
        }
    }
    emit completed(job,error);
    current.clear();
    jobs.removeFirst();
    emit jobsChanged();
    progress.clear();
    if (!error.isEmpty()) {
        status = error.left(180);
        resetWorker();
        emit message(status);
    } else
        status = QString("已完成 · %1 秒").arg(seconds, 0, 'f', 1);
    auto minutes = settings.value("idle", 5).toInt();
    if (jobs.isEmpty() && minutes >= 0)
        idle.start(minutes * 60000);
    emit changed();
    QTimer::singleShot(0, this, &Pictures::next);
}
List Pictures::gallery() const {
    List items;
    for (auto v : records) {
        auto r = v.toMap();
        r["url"] = QUrl::fromLocalFile(path("outputs/images/" + idOf(r) + ".png"));
        items << r;
    }
    return items;
}
void Pictures::favorite(QString key) {
    for (auto &v : records)
        if (idOf(v.toMap()) == key) {
            auto m = v.toMap();
            m["star"] = !m.value("star").toBool();
            if (History::picture("image", key, m))
                v = m;
            emit historyChanged();
            return;
        }
}
void Pictures::erase(QStringList keys) {
    for (int i = records.size() - 1; i >= 0; --i) {
        auto key = idOf(records[i].toMap());
        if (!keys.contains(key) || !under(home(), "outputs/images/" + key + ".png"))
            continue;
        QFile f(path("outputs/images/" + key + ".png"));
        if ((!f.exists() || f.remove()) && History::picture("image", key, {}))
            records.removeAt(i);
        else
            emit message("部分文件无法删除");
    }
    emit historyChanged();
}
void Pictures::exportImages(QStringList keys, QUrl dest, bool clean) {
    int count = 0;
    for (auto key : keys) {
        if (!dest.isLocalFile() || !under(home(), "outputs/images/" + key + ".png"))
            continue;
        auto src = path("outputs/images/" + key + ".png");
        auto target = QDir(dest.toLocalFile()).filePath(key + ".png");
        if (clean) {
            QFile f(target);
            if (f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                if (stripped(QImage(src)).save(&f, "PNG"))
                    ++count;
                else
                    f.remove();
            }
        } else if (QFile::copy(src, target))
            ++count;
    }
    emit message(QString("已导出 %1 / %2 张，同名文件保留").arg(count).arg(keys.size()));
}
void Pictures::copy(QString key) {
    if (under(home(), "outputs/images/" + key + ".png"))
        QGuiApplication::clipboard()->setImage(stripped(QImage(path("outputs/images/" + key + ".png"))));
}
#if !defined(Q_OS_MACOS) || defined(STUDIO_HEADLESS)
bool Pictures::supportsPhotos() const { return false; }
void Pictures::choosePhoto() {}
#endif
QString Pictures::referenceLabel(QString file) const {
    if (references.isValid() && file.startsWith(references.path() + "/")) return "已导入参考图";
    return QFileInfo(file).fileName();
}
QUrl Pictures::referencePreview(QString file) const {
    const auto localFile = resolve(file);
    return QFileInfo(localFile).isFile() ? QUrl::fromLocalFile(localFile) : QUrl{};
}
void Pictures::importReference(const QImage &image) {
    const auto file = references.isValid() ? references.filePath(id() + ".png") : QString();
    if (file.isEmpty() || image.isNull() || !stripped(image).save(file, "PNG")) {
        emit message("无法读取参考图，请重新选择");
        return;
    }
    emit referenceImported(file);
}
bool Pictures::pasteReference() {
    const auto *data = QGuiApplication::clipboard()->mimeData();
    if (!data) return false;
    if (data->hasUrls()) {
        const auto urls = data->urls();
        if (urls.size() == 1 && urls.first().isLocalFile()) {
            QImageReader reader(urls.first().toLocalFile());
            reader.setAutoTransform(true);
            if (reader.canRead()) {
                importReference(reader.read());
                return true;
            }
        }
    }
    if (!data->hasImage()) return false;
    importReference(QGuiApplication::clipboard()->image());
    return true;
}
void Pictures::restore(QUrl file) {
    QImageReader reader(file.toLocalFile(), "png");
    auto data = QJsonDocument::fromJson(QByteArray::fromBase64(reader.text(reader.textKeys().contains("ModelIsle") ? "ModelIsle" : "LLMStudio").toLatin1()))
                    .object()
                    .toVariantMap();
    Map job;
    for (auto key : {"prompt", "negative", "seed", "steps", "width", "height", "cfg", "strength", "scale"})
        if (data.contains(key))
            job[key] = data[key];
    if (job.contains("prompt"))
        emit restored(job);
    else
        emit message("没有可恢复的生成参数");
}
void Pictures::preset(QString name, Map data) {
    if (name.trimmed().isEmpty() || blocked())
        return;
    Map record;
    if (!data.isEmpty())
        record = {{"name", name},
                  {"prompt", data.value("prompt").toString()},
                  {"negative", data.value("negative").toString()}};
    if (!History::picture("preset", name, record)) {
        emit message("预设写入失败");
        return;
    }
    presets = History::pictures("preset");
    emit historyChanged();
}
void Pictures::presetsFile(QUrl file, bool save) {
    if (save) {
        QSaveFile out(file.toLocalFile());
        auto bytes = json(presets);
        if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit())
            emit message("预设导出失败");
    } else {
        QFile f(file.toLocalFile());
        if (!f.open(QIODevice::ReadOnly) || f.size() > 1024 * 1024) {
            emit message("无法读取预设");
            return;
        }
        auto list = QJsonDocument::fromJson(f.readAll()).array();
        if (list.isEmpty() || list.size() > 200) {
            emit message("预设格式无效或超过 200 条");
            return;
        }
        for (auto item : list) {
            auto o = item.toObject();
            if (o.contains("prompt"))
                preset(o.value("name").toString(), o.toVariantMap());
        }
    }
}

#include "Tools.h"
#include "network/DownloadRoute.h"
#include "LlamaRelease.h"
#ifndef STUDIO_HEADLESS
#include <QDesktopServices>
#endif
#ifdef Q_OS_WIN
#include "LocalBackend.h"
#endif
using namespace Data;
#ifdef Q_OS_WIN
static const QMap<QString, QStringList> channels{{"atomic", {"r5", "latest"}}, {"strata", {"cuda13"}},
                                                 {"llama", {"cuda12", "cpu"}}};
static const QMap<QString, QStringList> labels{{"atomic", {"r5 · CUDA 13", "最新 · CUDA 13"}},
                                               {"strata", {"Qwen4 · CUDA 13"}}, {"llama", {"CUDA 12.4", "CPU x64"}}};
#endif
static QString installedVersion(const QString &id) {
    return read(id + "/release.json")["version"].toString();
}
Tools::Tools(QObject *p, int row) : QObject(p), workerRow(row) {
    connect(this, &Tools::changed, this, &Tools::progressChanged);
    connect(&rate.timer, &QTimer::timeout, this, [this] {
        if (!archive) return;
        rate.sample(archive->size());
        emit progressChanged();
    });
}
Tools::Tools(QObject *p) : QObject(p) {
    for (int i = 0; i < specs.size(); ++i) {
        auto *worker = new Tools(this, i);
        workers << worker;
        connect(worker, &Tools::message, this, &Tools::message);
        connect(worker, &Tools::changed, this, [this, worker] {
            busy = std::any_of(workers.cbegin(), workers.cend(), [](Tools *w) { return w->busy; });
            status = worker->status;
            emit changed();
        });
    }
}
QString Tools::platform() const {
#ifdef Q_OS_WIN
    return "GitHub Releases  ·  Windows x64";
#elif defined(Q_OS_LINUX)
    return "GitHub Releases  ·  Linux x64";
#else
    return "官方稳定版本  ·  macOS ARM64";
#endif
}
double Tools::progress() const { return total > 0 ? double(bytes) / total : 0; }
List Tools::engines() const {
    List l;
#if defined(Q_OS_WIN) && !defined(STUDIO_HEADLESS)
    const auto backends = LocalBackend::configured();
#endif
    for (const auto &spec : specs) {
        auto *task = workers.isEmpty() ? const_cast<Tools *>(this) : workers.at(l.size());
        auto m = task->releases.value(spec.id);
        m["task"] = QVariant::fromValue(task);
        m["name"] = spec.display;
        m["id"] = spec.id;
        m["background"] = spec.background;
        m["directory"] = path(spec.directory());
        m["source"] = spec.source;
        m["options"] = spec.options;
        m["minContextK"] = 2;
#ifdef Q_OS_WIN
        const auto dir = spec.directory();
        // Capabilities of the managed packages, in the same order as the installer.
        m["minCuda"] = spec.id == "llama" ? QVariantList{12040, 0} : QVariantList{13000};
        if (spec.id == "strata") {
            m["matchFamily"] = "Qwen4-35B-A3B";
            m["matchParts"] = 2;
        }
        if (spec.id == "atomic") {
            m["matchFamily"] = "Qwen4-35B-A3B";
            m["minContextK"] = 8;
            m["textOnlyPackage"] = true;
        }
        m["choices"] = labels.value(spec.id);
        m["choice"] = task->variants.value(spec.id);
        m["active"] = task->activeRow == l.size();
        m["current"] = read(dir + "/studio-release.json").value("version");
#ifdef STUDIO_HEADLESS
        // Match the installed Windows release channel before falling back to CPU.
        const auto installed = m["current"].toString();
        const auto options = channels.value(spec.id);
        int choice = options.indexOf(installed.section(' ',-1));
        if (spec.id == "atomic" && !installed.isEmpty()) choice = installed.endsWith("-r5") ? 0 : 1;
        m["installedChoice"] = choice;
#endif
        m["backup"] = read("run/backups/" + spec.id + "/studio-release.json").value("version");
        m["available"] = !m.value("version").toString().isEmpty() && m["version"] != m["current"];
        m["hint"] = spec.id == "atomic" ? "含 Strata Control 接口。r5 的 Qwen4 仅支持文本。" :
                    spec.id == "strata" ? "本地启动 Qwen4 双分片 GGUF，使用 Strata Control 和 mmproj。" :
                    "下载 llama-server 及运行库，按模型设置 GPU 卸载和 KV 精度。";
#ifdef STUDIO_HEADLESS
        m["custom"] = QFileInfo::exists(path(dir)) && m["current"].toString().isEmpty();
#else
        for (const auto &backend : backends) {
            if (backend.toolId() != spec.id)
                continue;
            m["modelEntry"] = backend.entry;
            if (QDir(backend.root) != QDir(path(dir))) {
                m["directory"] = backend.root;
                m["hint"] = "使用自定义路径。下载管理仅适用于默认的 engines 目录。";
                m["custom"] = true;
            }
            break;
        }
#endif
#else
        auto current = installedVersion(spec.directory());
        const bool llama = spec.id == "llama";
        m["supportsDraft"] = spec.id == "splash";
        if (spec.id == "splash") m["minContextK"] = 1;
#ifdef Q_OS_LINUX
        m["choices"] = QStringList{"CPU · x64"};
#else
        m["choices"] = QStringList{llama ? "Metal / CPU · ARM64" : "Apple Silicon"};
#endif
        m["choice"] = 0;
        m["active"] = task->activeRow == l.size();
        m["custom"] = QFileInfo::exists(path(spec.directory())) && (current.isEmpty() ||
                      (llama && read(spec.directory() + "/release.json").value("tool") != "llama"));
        if (!current.isEmpty()) m["modelEntry"] = QVariantMap{{"id",spec.id}};
        if (m.contains("url"))
            m["packages"] = QVariantList{QVariantMap{{"name",QUrl(m["url"].toString()).fileName() +
                (m.value("size").toLongLong() > 0 ? " · " + QString::number(m["size"].toDouble()/1048576.,'f',1) + " MiB" : QString())}}};
        m["current"] = current;
        m["backup"] = installedVersion("run/backups/" + spec.id);
        m["available"] = llama ? m.value("version").toString().mid(1).toInt() > current.mid(1).toInt() :
            QVersionNumber::fromString(m["version"].toString()) > QVersionNumber::fromString(current);
#endif
        l << m;
    }
    return l;
}
void Tools::interruptForExit() {
    if (!workers.isEmpty()) {
        for (auto *task : workers) task->interruptForExit();
        return;
    }
    if (archive) return cancel();
    if (!busy)
        return;
#ifdef Q_OS_WIN
    if (!installer)
        return;
    // Once the helper starts swapping directories let it finish the transaction.
    if (workspace && !QDir(workspace->path()).mkdir("commit"))
        return;
    installer->kill();
#else
    for (auto *reply : net.findChildren<QNetworkReply *>())
        if (reply->isRunning())
            reply->abort();
#endif
}

void Tools::finish(QString msg) {
    engineLease.reset();
    stopReply();
    archive.reset();
    paused = false;
    activeRow = -1;
#ifdef Q_OS_WIN
    installer.clear();
    if (workspace) {
        if (QFileInfo::exists(workspace->filePath("prior")) || QFileInfo::exists(workspace->filePath("current")))
            workspace->setAutoRemove(false);
        workspace.reset();
    }
#endif
    busy = false;
    bytes = total = 0;
    status = msg;
    emit changed();
    emit message(msg);
}
void Tools::notes(int row) {
    if (row < 0 || row >= specs.size()) return;
    if (!workers.isEmpty()) return workers.at(row)->notes(row);
    if (row != workerRow) return;
    if (row < 0 || row >= specs.size())
        return;
#ifndef STUDIO_HEADLESS
    auto s = specs[row];
    auto ver = releases[s.id].value("tag").toString();
    QDesktopServices::openUrl(QUrl(s.release + (ver.isEmpty() ? "" : "tag/" + ver)));
#endif
}
void Tools::check(int row, QString route) {
    if (row < 0 || row >= specs.size()) return;
    if (!workers.isEmpty()) return workers.at(row)->check(row,route);
    if (row != workerRow) return;
    if (busy || row < 0 || row >= specs.size())
        return;
    if (!DownloadRoute::apply(net,DownloadRoute::resolve(route,true),true))
        return finish("代理地址无效");
    auto spec = specs[row];
#ifdef Q_OS_WIN
    windowsTool(row, "check");
    return;
#endif
    if (spec.endpoint.isEmpty())
        return;
    activeRow = row;
    releases.remove(spec.id);
    checkRelease(spec);
}

void Tools::checkRelease(ToolSpec spec, const Map &marker, const QString &pinned) {
    const bool readMarker = !marker.isEmpty() && pinned.isEmpty();
    QUrl url(spec.endpoint);
    if (readMarker) url = QUrl(marker.value("url").toString());
    else if (!pinned.isEmpty()) url = url.resolved(QUrl("tags/" + pinned));
    busy = true;
    status = readMarker ? "正在校验稳定版构建编号…" : pinned.isEmpty() ?
             "正在查询官方稳定版本…" : "正在核对平台构建 " + pinned + "…";
    emit changed();
    QNetworkRequest req(url);
    req.setTransferTimeout(20000);
    req.setRawHeader("User-Agent", "ModelIsle/0.1");
    if (!readMarker) req.setRawHeader("Accept", "application/vnd.github+json");
    auto *r = net.get(req);
    if (readMarker) {
        connect(r, &QNetworkReply::readyRead, r, [r] {
            if (r->bytesAvailable() > 64) r->abort();
        });
    }
    connect(r, &QNetworkReply::finished, this, [this, r, spec, marker, pinned, readMarker] {
        r->deleteLater();
        const int http = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (http == 403 || http == 429 || http >= 500) {
            if (readMarker) finish(QString("GitHub 构建编号获取失败（HTTP %1），请稍后重试").arg(http));
            else if (!pinned.isEmpty()) llamaPage(spec, pinned, marker);
            else fromReleasePage(spec);
            return;
        }
        if (r->error() != QNetworkReply::NoError) {
            finish(r->errorString());
            return;
        }
        const auto bytes = r->readAll();
        if (readMarker) {
            const auto tag = LlamaRelease::pinnedTag(marker,bytes);
            if (tag.isEmpty()) {
                finish("官方构建编号格式或 SHA-256 校验失败");
                return;
            }
            if (marker.value("page").toBool()) llamaPage(spec, tag, marker);
            else checkRelease(spec, marker, tag);
            return;
        }
        const auto document = QJsonDocument::fromJson(bytes);
        if (spec.id == "llama") {
            if (!document.isObject()) {
                finish("GitHub 返回的发布清单不完整，请重新检查");
                return;
            }
            auto match = LlamaRelease::asset(spec,document.object(),pinned);
            if (match.isEmpty()) {
                finish("未找到可验证的 " + (pinned.isEmpty() ? QString("稳定版构建信息") : pinned + " 当前平台发布包"));
                return;
            }
            acceptLlama(spec, match, marker);
            return;
        }
        const auto d = document.object();
        auto tag = d["tag_name"].toString();
        auto ver = tag.startsWith('v') ? tag.mid(1) : tag;
        if (d["prerelease"].toBool() || d["draft"].toBool() ||
            !QRegularExpression("^[0-9]+[.][0-9]+[.][0-9]+$").match(ver).hasMatch()) {
            finish("GitHub 未返回稳定版本");
            return;
        }
        const auto package = spec.id + "-" + ver + "-" + spec.pkg;
        for (auto v : d["assets"].toArray()) {
            auto a = v.toObject();
            auto digest = a["digest"].toString();
            auto url = a["browser_download_url"].toString();
            if (a["name"].toString() != package || url != spec.release + "download/" + tag + "/" + package)
                continue;
            if (!QRegularExpression("^sha256:[0-9a-f]{64}$").match(digest).hasMatch()) {
                finish("GitHub 缺少安装包的 SHA-256，已停止");
                return;
            }
            releases[spec.id] = {{"version", ver},
                                 {"tag", tag},
                                 {"url", url},
                                 {"sha256", digest.mid(7)},
                                 {"size", a["size"].toInteger()}};
            bool newer =
                QVersionNumber::fromString(ver) > QVersionNumber::fromString(installedVersion(spec.directory()));
            finish(newer ? "发现新版本 " + ver : "已是最新稳定版");
            return;
        }
        finish("GitHub 发布中没有匹配的 ARM64 命令行安装包");
    });
}
void Tools::install(int row, bool rollback, QString route) {
    if (row < 0 || row >= specs.size()) return;
    if (!workers.isEmpty()) return workers.at(row)->install(row, rollback,route);
    if (row != workerRow) return;
    if (busy || row < 0 || row >= specs.size())
        return;
    if (!DownloadRoute::apply(net,DownloadRoute::resolve(route,true),true))
        return finish("代理地址无效");
    if (QFileInfo::exists(path(specs[row].record()))) {
        finish("请先停止服务再安装或回退");
        return;
    }
    auto spec = specs[row];
    if (spec.pkg.isEmpty())
        return;
    auto meta = engines()[row].toMap();
    if (meta["custom"].toBool() || (!rollback && !meta["available"].toBool()) ||
        (rollback && meta["backup"].toString().isEmpty())) return;
    engineLease = std::make_unique<QLockFile>(path("run/engine-"+digest(spec.id)+".lock"));
    engineLease->setStaleLockTime(0);
    if (!engineLease->tryLock()) return finish("请先停止使用此工具的后台实例");
#ifdef Q_OS_WIN
    if (!meta.value("custom").toBool() && (!rollback || !meta.value("backup").toString().isEmpty()))
        windowsTool(row, rollback ? "rollback" : "install");
    return;
#endif
    busy = true;
    activeRow = row;
    status = rollback ? "正在检查备份…" : "正在下载官方安装包…";
    emit changed();
    if (rollback) {
        stage(spec, "", true);
        return;
    }
    download(QUrl(meta["url"].toString()));
}
void Tools::stopReply() {
    rate.stop();
    if (!payload) return;
    payload->disconnect(this);
    payload->abort();
    payload->deleteLater();
    payload.clear();
}
void Tools::pause() {
    if (!archive || paused) return;
    stopReply();
    bytes = archive->size();
    paused = true;
    status = "已暂停";
    emit changed();
}
void Tools::resume() {
    if (archive && paused) requestPackage();
}
void Tools::cancel() {
    if (!archive) return;
    stopReply();
    archive.reset();
#ifdef Q_OS_WIN
    helperError = "已取消下载";
    installer->kill();
#else
    finish("已取消下载");
#endif
}
void Tools::downloadError(QString error) {
    stopReply();
#ifdef STUDIO_HEADLESS
    // The CLI has no pause/resume UI. End the operation and report the original error.
    archive.reset();
#else
    if (archive) {
        paused = true;
        status = error;
        emit changed();
        emit message(error);
        return;
    }
#endif
#ifdef Q_OS_WIN
    helperError = error;
    installer->kill();
#else
    finish(error);
#endif
}
void Tools::download(QUrl url) {
    source = url;
    auto tmp = std::make_unique<QTemporaryFile>(path("cache/downloads/tool-XXXXXX"));
    if (!tmp->open()) return downloadError(tmp->errorString());
    archive = std::move(tmp);
    total = bytes = 0;
    requestPackage();
}
void Tools::requestPackage() {
    const qint64 offset = archive->size();
    QNetworkRequest req(source);
    ToolNetwork::prepare(req);
    req.setRawHeader("Accept-Encoding", "identity");
    if (offset) req.setRawHeader("Range", "bytes=" + QByteArray::number(offset) + "-");
    req.setTransferTimeout(45000);
    auto *r = net.get(req);
    payload = r;
    r->setReadBufferSize(4 * 1024 * 1024);
    paused = false;
    rate.start(offset);
    status = "正在下载官方安装包";
    connect(r, &QNetworkReply::readyRead, this, [this,r,offset] {
        const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (code != 200 && code != 206) { r->readAll(); return; }
        if (!r->property("started").toBool()) {
            r->setProperty("started",true);
            if (code == 206 && !r->rawHeader("Content-Range").startsWith("bytes " + QByteArray::number(offset) + "-"))
                return downloadError("服务器返回的续传位置有误");
            if (code == 200 && offset && (!archive->resize(0) || !archive->seek(0)))
                return downloadError("无法重置临时文件");
            if (code == 200 && offset) rate.start(0);
            total = archive->size() + r->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        }
        const auto block = r->readAll();
        if (archive->size() + block.size() > 4LL * 1024 * 1024 * 1024 ||
            archive->write(block) != block.size())
            return downloadError("写入失败或安装包超过 4 GiB");
    });
    connect(r, &QNetworkReply::downloadProgress, this, [this](qint64, qint64) {
        bytes = archive->size();
        emit progressChanged();
    });
    connect(r, &QNetworkReply::finished, this, [this,r] {
        payload.clear();
        r->deleteLater();
        if (r->error() != QNetworkReply::NoError) return downloadError(ToolNetwork::error(r));
        if (!r->property("started").toBool() || !archive->flush())
            return downloadError("安装包为空或写入失败");
        // Publish the final write even for small or chunked responses.
        bytes = total = archive->size();
        emit progressChanged();
        rate.stop();
        archive->close();
#ifdef Q_OS_WIN
        if (!archive->rename(workspace->filePath("payload.part"))) {
            archive.reset();
            return downloadError("保存安装包失败");
        }
#else
        const auto file = archive->fileName();
#endif
        archive->setAutoRemove(false);
        archive.reset();
#ifdef Q_OS_WIN
        status = "正在校验 SHA-256";
        emit changed();
        installer->write("ok\n");
#else
        stage(specs.at(workerRow), file, false);
#endif
    });
    emit changed();
}
void Tools::stage(ToolSpec spec, QString archive, bool rollback) {
    status = rollback ? "正在校验并回退…" : "正在验证 SHA-256 与启动参数…";
    emit changed();
    auto *p = new QProcess(this);
    p->setProcessChannelMode(QProcess::MergedChannels);
    connect(p, &QProcess::errorOccurred, this, [this, p, archive](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            if (!archive.isEmpty())
                QFile::remove(archive);
            finish(p->errorString());
            p->deleteLater();
        }
    });
    connect(p, &QProcess::finished, this, [this, p, archive](int code, QProcess::ExitStatus result) {
        p->deleteLater();
        if (!archive.isEmpty())
            QFile::remove(archive);
        if (code || result != QProcess::NormalExit) {
            finish("安装未完成：" + QString::fromUtf8(p->readAll()).right(300));
            return;
        }
        finish("工具版本已切换，启动参数和模型均保留");
    });
    p->setWorkingDirectory(home());
    QFile helper(":/scripts/update-tool.py");
    helper.open(QIODevice::ReadOnly);
#ifdef Q_OS_LINUX
    const auto python = QStandardPaths::findExecutable("python3");
#else
    auto python = path(Registry::defaultTool().python);
    // Apple's /usr/bin/python3 may lack tarfile's secure data filter.
    if (!QFileInfo(python).isExecutable()) python = QStandardPaths::findExecutable("python3");
#endif
    p->start(QFileInfo(python).isExecutable() ? python : "/usr/bin/python3",
             {"-I", "-B", "-c", QString::fromUtf8(helper.readAll()), spec.id, archive,
                                 rollback ? "rollback" : releases[spec.id]["version"].toString(),
                                 releases[spec.id]["sha256"].toString()});
    QFile controller(":/scripts/splash-control.py");
    if (controller.open(QIODevice::ReadOnly)) p->write(controller.readAll());
    p->closeWriteChannel();
}
void Tools::acceptLlama(ToolSpec spec, Map match, const Map &marker) {
    if (match.take("marker").toBool()) {
        checkRelease(spec, match);
        return;
    }
    const auto build = match.value("version").toString();
    if (!marker.isEmpty()) {
        match["tag"] = marker.value("tag");
        match["hint"] = "官方稳定版 " + marker.value("tag").toString() + " 指定的构建 " + build;
    }
    releases[spec.id] = match;
    finish("已核对 当前平台发布包 " + build);
}

void Tools::llamaPage(ToolSpec spec, QString tag, Map marker) {
    const QUrl url(spec.release + "expanded_assets/" + tag);
    status = "正在通过 GitHub 发布页校验 " + tag + "…";
    emit changed();
    QNetworkRequest req(url);
    req.setTransferTimeout(20000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    auto *r = net.get(req);
    connect(r, &QNetworkReply::readyRead, r, [r] {
        if (r->bytesAvailable() > 4*1024*1024) r->abort();
    });
    connect(r, &QNetworkReply::finished, this, [this,r,spec,tag,marker] {
        r->deleteLater();
        if (r->error() != QNetworkReply::NoError || r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
            finish("GitHub 发布页获取失败：" + r->errorString());
            return;
        }
        auto match = LlamaRelease::pageAsset(spec,tag,r->readAll());
        if (match.isEmpty()) {
            finish("无法核实 GitHub 发布页 " + tag + " 的文件或 SHA-256");
            return;
        }
        acceptLlama(spec,match,marker);
    });
}

void Tools::fromReleasePage(ToolSpec spec) {
    // GitHub API anonymous rate limits do not affect the official release page.
    status = "通过 GitHub 发布页检查版本…";
    emit changed();
    QUrl latest(spec.release + "latest");
    QNetworkRequest req(latest);
    req.setTransferTimeout(20000);
    auto *r = net.get(req);
    connect(r, &QNetworkReply::finished, this, [this, r, spec] {
        r->deleteLater();
        if (r->error() != QNetworkReply::NoError) {
            finish(r->errorString());
            return;
        }
        const QString prefix = spec.release + "tag/";
        const auto page = r->url().toString();
        const QString tag = page.mid(prefix.size());
        if (spec.id == "llama") {
            if (!page.startsWith(prefix) || (!LlamaRelease::buildTag(tag) &&
                !QRegularExpression("^v[0-9]+[.][0-9]+[.][0-9]+$").match(tag).hasMatch())) {
                finish("无法确认 llama.cpp 官方稳定版本");
                return;
            }
            llamaPage(spec,tag);
            return;
        }
        if (!page.startsWith(prefix) ||
            !QRegularExpression("^v?[0-9]+[.][0-9]+[.][0-9]+$").match(tag).hasMatch()) {
            finish("无法确认 GitHub 最新的稳定版本");
            return;
        }
        auto ver = tag.startsWith('v') ? tag.mid(1) : tag;
        QString url = spec.release + "download/" + tag + "/" + spec.id + "-" + ver + "-" + spec.pkg;
        QNetworkRequest verify{QUrl(url + ".sha256")};
        verify.setTransferTimeout(20000);
        auto *reply = net.get(verify);
        connect(reply, &QNetworkReply::finished, this, [this, reply, ver, tag, url, spec] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                finish(reply->errorString());
                return;
            }
            auto hash = QString::fromLatin1(reply->readAll().trimmed());
            if (!QRegularExpression("^[0-9a-f]{64}$").match(hash).hasMatch()) {
                finish("发布包校验值不可用");
                return;
            }
            releases[spec.id] = {{"version", ver}, {"tag", tag}, {"url", url}, {"sha256", hash}};
            bool newer =
                QVersionNumber::fromString(ver) > QVersionNumber::fromString(installedVersion(spec.directory()));
            finish(newer ? "发现新版本 " + ver : "已是最新稳定版");
        });
    });
}

void Tools::variant(int row, int index) {
    if (row < 0 || row >= specs.size()) return;
    if (!workers.isEmpty()) return workers.at(row)->variant(row, index);
    if (row != workerRow) return;
#ifdef Q_OS_WIN
    if (busy || row < 0 || row >= specs.size())
        return;
    const auto id = specs[row].id;
    if (index < 0 || index >= channels.value(id).size())
        return;
    variants[id] = index;
    releases.remove(id);
    status.clear();
    emit changed();
#endif
}

#ifdef Q_OS_WIN
// Python parses release pages and verifies archives. All requests use Qt's
// proxy selection, TLS backend and per-tool network manager on both systems.
void Tools::githubRequest(const QJsonObject &request) {
    const QUrl url(request.value("github").toString());
    if (url.scheme() != "https" || url.host() != "github.com" || url.port(443) != 443 ||
        !url.userInfo().isEmpty() || payload || archive)
        return downloadError("发布请求无效");
    if (request.value("package").toBool()) {
        if (!workspace) return downloadError("缺少安装暂存目录");
        return download(url);
    }
    QNetworkRequest req(url);
    ToolNetwork::prepare(req);
    req.setTransferTimeout(30000);
    auto *r = net.get(req);
    payload = r;
    connect(r, &QNetworkReply::readyRead, this, [this,r] {
        if (r->bytesAvailable() > 8 * 1024 * 1024) downloadError("发布清单过大");
    });
    connect(r, &QNetworkReply::finished, this, [this,r] {
        payload.clear();
        r->deleteLater();
        if (r->error() != QNetworkReply::NoError) return downloadError(ToolNetwork::error(r));
        installer->write(r->readAll().toBase64() + "\n");
    });
}
void Tools::windowsTool(int row, const QString &action) {
    helperError.clear();
    const auto spec = specs[row];
    const auto python = QStandardPaths::findExecutable("python.exe");
    QFile script(":/scripts/windows-tools.py");
    if (python.isEmpty() || !script.open(QIODevice::ReadOnly)) {
        finish("无法启动下载管理，请检查 Python 3 和安装文件");
        return;
    }
    auto lock = std::make_shared<QLockFile>(path(spec.record()));
    if (action != "check" && !lock->tryLock()) {
        finish("工具正在使用，请先停止服务");
        return;
    }
    if (action != "check") {
        workspace = std::make_unique<QTemporaryDir>(path("cache/downloads/" + spec.id + "-XXXXXX"));
        if (!workspace->isValid()) {
            finish("无法创建工具暂存目录");
            return;
        }
    }
    const auto tag = releases.value(spec.id).value("tag", "-").toString();
    if (action == "check")
        releases.remove(spec.id);
    activeRow = row;
    busy = true;
    status = action == "check" ? "正在检查 GitHub 发布包…" : action == "rollback" ? "正在回退…" : "正在核对下载版本…";
    emit changed();
    auto *p = new QProcess(this);
    installer = p;
    p->setWorkingDirectory(home());
    p->setProcessChannelMode(QProcess::MergedChannels);
    auto response = std::make_shared<QJsonObject>();
    connect(p, &QProcess::readyRead, this, [this, p, response] {
        while (p->canReadLine()) {
            const auto line = p->readLine();
            const auto data = QJsonDocument::fromJson(line).object();
            if (data.contains("github")) {
                githubRequest(data);
                continue;
            }
            if (!data.contains("status")) {
                *response = data.isEmpty() ? QJsonObject{{"error", QString::fromUtf8(line).trimmed()}} : data;
                continue;
            }
            const auto next = data["status"].toString();
            const auto done = data["done"].toInteger();
            if (status == next && done < total && done - bytes < 8 * 1024 * 1024)
                continue;
            status = next;
            bytes = done;
            total = data["total"].toInteger();
            emit changed();
        }
    });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            p->deleteLater();
            finish(p->errorString());
        }
    });
    connect(p, &QProcess::finished, this, [this, p, lock, response, spec, action](int code, QProcess::ExitStatus state) {
        if (lock->isLocked())
            lock->unlock();
        p->deleteLater();
        if (!helperError.isEmpty()) return finish(helperError);
        const auto result = response->value("result").toObject().toVariantMap();
        if (code || state != QProcess::NormalExit || result.value("tool") != spec.id) {
            finish(spec.display + " 操作失败 · " + response->value("error").toString("请检查网络与安装目录").right(260));
            return;
        }
        if (action == "check") {
            releases[spec.id] = result;
            finish(spec.display + " · 可用版本 " + result.value("version").toString());
        } else
            finish(spec.display + " 已切换到 " + result.value("version").toString());
    });
    // Keep stdin open for release metadata and download acknowledgements.
    QStringList args{"-I", "-B", "-X", "utf8", "-c", QString::fromUtf8(script.readAll()), action, spec.id,
                     channels[spec.id].at(variants.value(spec.id)), tag, "studio"};
    if (workspace)
        args << workspace->path();
    p->start(python, args);

}
#endif

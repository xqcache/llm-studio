#include "ImageRelease.h"
#include "network/DownloadRoute.h"
#include "Pictures.h"
#include "engine/Registry.h"
using namespace Data;
namespace {
QNetworkReply *get(QNetworkAccessManager &net, QString url) {
    QNetworkRequest r{QUrl(url)};
    r.setTransferTimeout(30000);
    r.setRawHeader("User-Agent", "LLM-Studio");
    return net.get(r);
}
List entries(QString repo, const QJsonObject &obj) {
    auto rev = obj.value("sha").toString();
    List files;
    if (!safeRepo(repo) || !rev.contains(QRegularExpression("^[a-f0-9]{40}$")))
        return {};
    for (auto entry : obj.value("siblings").toArray()) {
        auto v = entry.toObject();
        auto f = v.value("rfilename").toString();
        auto l = v.value("lfs").toObject();
        auto size = v.value("size").toInteger(l.value("size").toInteger());
        if (!safe(f) || size < 1 ||
            !f.contains(QRegularExpression("\\.(gguf|safetensors|json|jinja|model|npz|sft|txt|tiktoken)$",
                                           QRegularExpression::CaseInsensitiveOption)))
            continue;
        Map item{{"repo", repo},
                 {"file", f},
                 {"size", size},
                 {"rel", "models/images/" + repo + "/" + rev.left(12) + "/" + f},
                 {"url", Registry::modelEndpoint + repo + "/resolve/" + rev + "/" + f}};
        if (l.value("sha256").toString().size() == 64)
            item["sha256"] = l.value("sha256").toString();
        else if (size <= 16777216 && v.value("blobId").toString().size() == 40)
            item["gitBlob"] = v.value("blobId").toString();
        else
            continue;
        files << item;
    }
    return files;
}
} // namespace
List Pictures::versionFiles(const QJsonObject &obj) {
    return entries(obj["id"].toString(), obj);
}
QStringList Pictures::downloadedCandidates() const {
    QStringList present;
    for (const auto &v : candidates) {
        const auto entry = v.toMap();
        const auto rel = entry.value("rel").toString();
        const QFileInfo file(path(rel));
        if (!invalidComponents.contains(rel) && file.isFile() && file.size() == entry.value("size").toLongLong()
            && under(home(), rel))
            present << rel;
    }
    return present;
}
void Pictures::scan() {
    files.clear();
    QDirIterator it(path("models"), {"*.gguf", "*.safetensors", "*.sft", "model_index.json", "*.npz"},
                    QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    QSet<QString> dirs;
    while (it.hasNext()) {
        auto file = QDir(home()).relativeFilePath(it.next());
        if (!file.endsWith(".json"))
            files << file;
        if (file.startsWith("models/images/"))
            dirs.insert(file.section('/', 0, 4));
    }
    for (auto dir : dirs)
        files << dir + "/";
    emit catalogChanged();
}
List Pictures::inventory() const {
    // Include unconfigured downloads, grouping directory models by revision.
    List list;
    QSet<QString> configured, directories;
    QHash<QString,QString> components;
    for (auto v : profiles) {
        auto item = v.toMap();
        configured.insert(item["model"].toString());
        for (const auto *role : {"encoder", "vae"})
            if (!item.value(role).toString().isEmpty()) components.insert(item.value(role).toString(), role);
        item["part"] = false;
        list << item;
    }
    for (auto v : files) {
        auto file = v.toString();
        if (file.section('/', 5, 5) == "transformer")
            directories.insert(file.section('/', 0, 4));
    }
    static const QRegularExpression component(
        R"((?:^|/)(?:text_encoders?|text_encoder_2|vae|clip|ae[.]|t5[_-])|lora|lightning|controlnet)",
        QRegularExpression::CaseInsensitiveOption);
    for (auto v : files) {
        auto file = v.toString();
        if (!file.startsWith("models/images/") || configured.contains(file))
            continue;
        bool directory = directories.contains(file.section('/', 0, 4));
        auto relative = file.section('/', 5);
        if (relative.isEmpty() && !directory)
            continue;
        if (directory && (relative.startsWith("transformer/") || relative.startsWith("text_encoder/") ||
                          relative.startsWith("text_encoder_2/") || relative.startsWith("vae/")))
            continue;
        const auto role = components.contains(file) ? components.value(file) : componentRole(file);
        const bool part = !role.isEmpty() || file.section('/', 3).contains(component);
        list << Map{{"model", file}, {"part", part}, {"componentRole", role}};
    }
    return list;
}

Map Pictures::describe(QString file) const {
    auto full = resolve(file);
    QFileInfo info(full);
    auto repo = file.startsWith("models/images/") ? file.section('/', 2, 3) : QString();
    const auto name = info.isDir() ? repo.section('/', -1) : info.completeBaseName();
    static const QRegularExpression quant(
        R"((?:^|[-._ ])((?:I?Q[0-9]|BF16|F16|FP16|FP8|[0-9]+bit)[a-z0-9_]*)(?:[.-]|$))",
        QRegularExpression::CaseInsensitiveOption);
    auto label = quant.match(name).captured(1).toUpper();
    qint64 size = info.isFile() ? info.size() : 0;
    if (info.isDir()) {
        QDirIterator it(full, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (it.hasNext())
            size += it.nextFileInfo().size();
    }
    return {{"file", file},
            {"name", name},
            {"repo", repo},
            {"exists", info.exists()},
            {"size", size},
            {"format", label.isEmpty() ? (info.isDir() ? QString("目录") : info.suffix().toUpper()) : label}};
}
void Pictures::stopCards() {
    discovery.cancelPaging();
    if (!cards.busy()) return;
    cards.stop();
    emit found();
    emit cardProgress();
}
void Pictures::checkCards(QString owner, bool retry) {
    if (searching) return;
    cards.start(results, owner, retry, [this] {
        emit found();
        emit cardProgress();
    });
    emit cardProgress();
}
void Pictures::search(QString term, QString type) {
    stopCards();
    queryTerm = term;
    if (safeRepo(term)) {
        inspect(term);
        return;
    }
    discovery.leave();
    auto revision = ++queryRevision;
    searching = true;
    inspecting.clear();
    queryStatus = "正在搜索模型…";
    emit found();
    QString filter = type == "lora" ? "lora" : type == "all" ? "" : "text-to-image";
    auto reply =
        get(net, Registry::modelEndpoint + "api/models?limit=100&sort=downloads&direction=-1&expand[]=sha&expand[]=downloads&expand[]=tags&search=" +
                     QString::fromLatin1(QUrl::toPercentEncoding(term)) +
                     (filter.isEmpty() ? "" : "&filter=" + filter));
    connect(reply, &QNetworkReply::finished, this, [this, reply, revision] {
        reply->deleteLater();
        if (revision != queryRevision)
            return;
        results.clear();
        auto response = QJsonDocument::fromJson(reply->readAll());
        for (auto v : response.array()) {
            auto obj = v.toObject();
            auto repo = obj.value("id").toString();
            if (!safeRepo(repo))
                continue;
            auto tags = obj["tags"].toVariant().toStringList();
            const auto kind = tags.contains("lora") ? "LoRA"
                : tags.contains("gguf") || repo.contains("gguf", Qt::CaseInsensitive) ? "GGUF"
                : tags.contains("safetensors") ? "Safetensors" : "模型仓库";
            Map item{{"repo", repo}, {"downloads", obj["downloads"].toInteger()}, {"kind", kind}};
            cards.annotate(item, obj, tags);
            results << item;
        }
        discovery.versions.prime(results);
        searching = false;
        queryStatus.clear();
        if (reply->error() || !response.isArray())
            queryStatus = "仓库查询失败，请检查网络后重试";
        else if (results.isEmpty())
            queryStatus = "没有匹配结果，请尝试全部类型或输入作者/仓库";
        emit found();
        emit searchCompleted();
    });
}
void Pictures::inspect(QString repo, bool fresh) {
    if (!safeRepo(repo)) return;
    cancelDependencies();
    const auto revision = ++queryRevision;
    if (fresh || !discovery.versions.contains(repo)) {
        searching = true;
        inspecting = repo;
        queryStatus = "正在读取版本与组件…";
        emit found();
    }
    discovery.versions.inspect(repo, [this, repo, revision](List files, QString error) {
        if (revision != queryRevision) return;
        inspecting.clear();
        searching = false;
        queryStatus.clear();
        candidates = std::move(files);
        if (candidates.isEmpty()) {
            queryStatus = error.isEmpty() ? "未找到可校验的模型文件" : error;
            emit message(queryStatus);
        }
        emit found();
        if (!candidates.isEmpty()) emit inspected(repo);
    }, fresh);
}
void Pictures::components(QString kind, bool acceleration) {
    if (acceleration) {
        if (kind != "qwen2512")
            return;
        const QString repo = "lightx2v/Qwen-Image-2512-Lightning";
        auto reply = get(net, Registry::modelEndpoint + "api/models/" + repo + "?blobs=true");
        connect(reply, &QNetworkReply::finished, this, [this, reply, repo] {
            reply->deleteLater();
            candidates = entries(repo, QJsonDocument::fromJson(reply->readAll()).object());
            emit found();
            for (auto v : candidates) {
                auto m = v.toMap();
                if (m["file"] == "Qwen-Image-2512-Lightning-4steps-V1.0-bf16.safetensors") {
                    emit plan({m}, repo + "\n" + m["file"].toString() + " · " +
                                       QLocale().formattedDataSize(m["size"].toLongLong()) +
                                       "\n下载后在高级参数中选择该 LoRA。");
                    return;
                }
            }
            emit message("无法核实该版本的加速组件");
        });
        return;
    }
    cancelDependencies();
    auto sources = componentSources(kind);
    if (!sources.isEmpty()) resolveDependencies(dependencyRevision, sources, true);
}
void Pictures::completeLocal(QString file) {
    const auto model = automaticProfile(file);
    if (model.isEmpty() || file.endsWith('/')) return;
    cancelDependencies();
    const auto sources = componentSources(model["kind"].toString());
    if (sources.isEmpty()) return;
    dependencyWeight = file;
    resolveDependencies(dependencyRevision, sources, true);
}
List Pictures::downloads() const {
    List result;
    for (auto t : transfers)
        result << QVariant::fromValue(t);
    return result;
}
void Pictures::fetch(List entries, QString name, std::function<QString(List)> publish, bool tool, QString route) {
    auto task = new Transfer(this);
    transfers << task;
    task->setProperty("parts", entries);
    connect(task, &Transfer::message, this, &Pictures::message);
    connect(task, &Transfer::tasksChanged, this, [this, task] {
        if (!task->busy()) {
            if (task->property("tool").toBool() && installation.startsWith("下载中"))
                installError("已取消安装");
            transfers.removeAll(task);
            task->deleteLater();
        }
        emit transfersChanged();
        emit changed();
    });
    connect(task, &Transfer::validated, this, [task, publish](Map, List staged) {
        auto error = publish(staged);
        task->complete(error.isEmpty(), error);
    });
    task->setProperty("tool", tool);
    Map job{{"id",id()},{"repo",name},{"quant","图片生成"},{"picture",true}};
    if (!route.isEmpty()) job["downloadProxyOverride"] = route;
    task->begin(job, entries);
}
void Pictures::configureDownloaded(const List &entries, const QString &primary, const List &parts) {
    // Only register complete, validated downloads. Never change the user's current selection.
    QSet<QString> installed, configured;
    for (const auto &v : profiles) configured.insert(v.toMap()["model"].toString());
    for (const auto &v : entries) installed.insert(v.toMap()["rel"].toString());
    QSet<QString> models;
    for (const auto &file : installed) {
        if (file.section('/',5).startsWith("transformer/"))
            models.insert(file.section('/',0,4) + "/");
        else if (selectable(file, "model"))
            models.insert(file);
    }
    if (!primary.isEmpty() && !parts.isEmpty() && files.contains(primary)) models.insert(primary);
    for (const auto &file : models) {
        if (configured.contains(file)) continue;
        auto m = automaticProfile(file);
        if (m.isEmpty()) continue;
        const auto sources = componentSources(m["kind"].toString());
        if (!file.endsWith('/') && !sources.isEmpty()) {
            if (primary != file || parts.size() != sources.size()) continue;
            m.remove("encoder");
            m.remove("vae");
            for (const auto &v : parts) {
                const auto part = v.toMap();
                const auto role = part.value("role").toString();
                auto rel = part.value("local").toString();
                if (rel.isEmpty()) {
                    rel = part.value("entry").toMap().value("rel").toString();
                    if (!installed.contains(rel)) continue;
                }
                if (!part.contains("error") && files.contains(rel)) m[role] = rel;
            }
        }
        if (!validate(m).isEmpty()) continue;
        m["id"] = id();
        storeProfile(m, false);
    }
}
void Pictures::download(List requested, QString route) {
    if (blocked() || requested.isEmpty())
        return;
    List batch;
    for (auto entry : requested) {
        auto m = entry.toMap();
        if ((!candidates.contains(m) && !dependencyFiles.contains(m)) || batch.contains(m)) {
            emit message("文件清单已改变，请重新选择");
            return;
        }
        auto rel = m["rel"].toString();
        if (!under(home(), rel)) {
            emit message("路径无效");
            return;
        }
        for (auto t : transfers)
            if (t->property("parts").toList().contains(m)) {
                emit message("文件已在下载");
                return;
            }
        if (QFileInfo::exists(path(rel))) {
            if (invalidComponents.contains(rel) || QFileInfo(path(rel)).size() != m.value("size").toLongLong()) {
                emit message("存在同名文件，请先检查");
                return;
            }
            continue;
        }
        batch << entry;
    }
    if (batch.isEmpty()) {
        emit message("所选文件已存在");
        scan();
        return;
    }
    // The picker may have been reused by the time this finishes. A partial
    // directory selection must not register as a complete model.
    const bool complete = !candidates.isEmpty() && std::all_of(candidates.cbegin(), candidates.cend(),
        [&requested](const QVariant &item) { return requested.contains(item); });
    fetch(batch, batch.first().toMap()["repo"].toString(),
          [this, primary = dependencyWeight, parts = checkedParts, complete](List staged) -> QString {
        for (auto v : staged) {
            auto f = v.toMap();
            auto rel = f.value("rel").toString();
            if (!under(home(), rel) || !QDir().mkpath(QFileInfo(path(rel)).absolutePath()) ||
                !QFile::rename(f["tmp"].toString(), path(rel)))
                return "无法安装文件 " + rel;
            invalidComponents.remove(rel);
        }
        scan();
        if (!complete) {
            staged.removeIf([](const QVariant &item) {
                return item.toMap().value("rel").toString().section('/',5).startsWith("transformer/");
            });
        }
        configureDownloaded(staged, primary, parts);
        return {};
    }, false, route);
}
void Pictures::installError(QString error) {
    installation.clear();
    emit catalogChanged();
    emit changed();
    emit message(error);
}
void Pictures::checkTool(QString engine, QString route) {
    if (blocked() || releases.value(engine).toMap().value("checking").toBool())
        return;
    bool known = false;
    for (auto tool : engines())
        if (idOf(tool.toMap()) == engine)
            known = true;
    if (!known)
        return;
    auto *manager = new QNetworkAccessManager(this);
    if (!DownloadRoute::apply(*manager,DownloadRoute::resolve(route,true),true)) {
        manager->deleteLater();
        return emit message("代理地址无效");
    }
    releases[engine] = Map{{"checking", true}};
    emit releasesChanged();
    auto complete = [this, engine, manager](Map asset, QString error) {
        manager->deleteLater();
        if (!error.isEmpty())
            asset = {{"error", error}};
        releases[engine] = asset;
        emit releasesChanged();
    };
    auto lookup =
        new ImageRelease::Lookup(*manager, engine, [this, engine, complete, manager](Map asset, QString error) mutable {
            if (engine != "mlx" || !error.isEmpty())
                return complete(asset, error);
            // uv is only the bootstrap tool. Display and install the actual Python package version.
            auto reply = get(*manager, "https://pypi.org/pypi/mflux/json");
            connect(reply, &QNetworkReply::finished, this, [asset, reply, complete]() mutable {
                reply->deleteLater();
                QVersionNumber best;
                auto versions = QJsonDocument::fromJson(reply->readAll()).object()["releases"].toObject();
                for (auto tag : versions.keys()) {
                    if (!tag.contains(QRegularExpression("^0[.]25[.][0-9]+$")))
                        continue;
                    auto version = QVersionNumber::fromString(tag);
                    for (auto file : versions[tag].toArray())
                        if (!file.toObject()["yanked"].toBool() && version > best)
                            best = version;
                }
                if (best.isNull())
                    return complete({}, "暂时无法从 PyPI 确认兼容版本，请重新检查。");
                asset["bootstrap"] = asset["version"];
                asset["version"] = best.toString();
                complete(asset, {});
            });
        });
    lookup->start();
}
void Pictures::install(QString engine, QString route) {
    route = DownloadRoute::resolve(route,true);
    if (route.isEmpty()) return emit message("代理地址无效");
    if (blocked() || !installation.isEmpty() || !jobs.isEmpty() || loaded()) {
        emit message("请先释放图片模型并等待当前任务完成");
        return;
    }
    auto asset = releases.value(engine).toMap();
    if (!asset.contains("sha256") || asset.value("size").toLongLong() <= 0) {
        emit message("请先检查可用版本");
        return;
    }
    installer.setProcessEnvironment(DownloadRoute::environment(route));
    installation = "下载中 · 见下载管理";
    emit catalogChanged();
    auto version = asset["version"].toString();
    fetch({asset}, "引擎 · " + engine, [this, engine, version](List parts) -> QString {
        unpack(engine, parts.first().toMap()["tmp"].toString(), version);
        return {};
    }, true, route);
}
void Pictures::step(QString exe, QStringList args, std::function<void()> success) {
    installer.disconnect(this);
    connect(&installer, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            installError(installer.errorString());
    });
    connect(&installer, &QProcess::finished, this, [this, success](int code, QProcess::ExitStatus status) {
        auto err = installer.readAllStandardError();
        installer.setProperty("result", installer.readAllStandardOutput().trimmed());
        if (code || status != QProcess::NormalExit)
            installError("安装失败 · " + QString::fromUtf8(err.right(350)));
        else
            success();
    });
    installer.start(exe, args);
}
void Pictures::unpack(QString engine, QString file, QString version) {
    installation = "正在安装…";
    emit catalogChanged();
    auto dir = path("engines/images/stage-" + id());
    if (!QDir().mkpath(dir)) {
        installError("无法创建临时目录");
        return;
    }
#ifdef Q_OS_WIN
    auto tar = qEnvironmentVariable("SystemRoot") + "/System32/tar.exe";
#else
    QString tar = "/usr/bin/tar";
#endif
    step(tar, {"-xf", file, "-C", dir}, [this, engine, dir, file, version] {
        QFile::remove(file);
        if (engine == "sd") {
            auto binary = dir + "/" + QFileInfo(executable(engine)).fileName();
            QFile::setPermissions(binary, QFile::permissions(binary) | QFile::ExeOwner);
            if (!QFileInfo(binary).isExecutable()) {
                installError("发行包缺少 sd-server");
                return;
            }
            step(binary, {"--help"}, [this, engine, dir, version] { commitInstall(engine, dir, version); });
            return;
        }
        const auto uv = dir + "/uv-aarch64-apple-darwin/uv";
        auto env = installer.processEnvironment();
        env.insert("UV_PYTHON_INSTALL_DIR", path("runtimes/python"));
        env.insert("UV_NO_CACHE", "1");
        env.insert("UV_LINK_MODE", "copy");
        installer.setProcessEnvironment(env);
        step(uv, {"python", "install", "3.12", "--no-bin"}, [this, dir, engine, uv, version] {
            QDir runtimes(path("runtimes/python"));
            auto list = runtimes.entryList({"cpython-3.12.*-macos-aarch64*"}, QDir::Dirs, QDir::Name);
            if (list.isEmpty()) {
                installError("未找到独立 Python 环境");
                return;
            }
            auto rel = "runtimes/python/" + list.last() + "/bin/python3.12";
            auto py = path(rel);
            step(uv, {"pip", "install", "--python", py, "--target", dir + "/packages", "mflux==" + version},
                 [this, dir, engine, py, rel] {
                     step(
                         py,
                         {"-I", "-c",
                          "import sys; sys.path.insert(0,sys.argv[1]); import mflux.models.z_image, "
                          "mflux.models.qwen, importlib.metadata; print(importlib.metadata.version('mflux'))",
                          dir + "/packages"},
                         [this, dir, engine, rel] {
                             commitInstall(engine, dir, installer.property("result").toString() + "|" + rel);
                         });
                 });
        });
    });
}
void Pictures::commitInstall(QString engine, QString folder, QString version) {
    auto dest = path("engines/images/" + engine);
    auto previous = dest + ".old";
    QDir d;
    if (loaded() || !jobs.isEmpty() ||
        !write(QDir(home()).relativeFilePath(folder) + "/version.json",
               {{"version", version.section('|', 0, 0)}, {"python", version.section('|', 1)}})) {
        installError("工具正在使用或版本写入失败");
        return;
    }
    if (d.exists(dest)) {
        if ((d.exists(previous) && !QDir(previous).removeRecursively()) || !d.rename(dest, previous)) {
            installError("无法保留旧版本");
            return;
        }
    }
    if (!d.rename(folder, dest)) {
        d.rename(previous, dest);
        installError("安装目录不可用");
        return;
    }
    installation.clear();
    emit catalogChanged();
    emit changed();
    emit message("推理工具安装完成");
}
void Pictures::manage(QString engine, bool remove) {
    if ((engine != "sd" && engine != "mlx") || blocked() || !jobs.isEmpty() || loaded() ||
        !installation.isEmpty()) {
        emit message("请先释放模型并等待当前任务完成");
        return;
    }
    auto dir = path("engines/images/" + engine);
    QDir d;
    if (remove) {
        if (!QFile::moveToTrash(dir)) {
            emit message("无法移到废纸篓");
            return;
        }
    } else {
        auto tmp = dir + "-" + id();
        if (!d.rename(dir + ".old", tmp)) {
            emit message("找不到上一版");
            return;
        }
        if (d.exists(dir) && !d.rename(dir, dir + ".old")) {
            d.rename(tmp, dir + ".old");
            emit message("工具文件被占用");
            return;
        }
        if (!d.rename(tmp, dir)) {
            d.rename(dir + ".old", dir);
            d.rename(tmp, dir + ".old");
            emit message("回退失败");
            return;
        }
    }
    emit catalogChanged();
}

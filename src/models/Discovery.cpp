#include "Discovery.h"

using namespace Data;

Discovery::Discovery(bool images, List &rows, ModelCards &cards)
    : images(images), rows(rows), cards(cards) {}

QVariant Discovery::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || role != Qt::UserRole) return {};
    return shown.value(index.row());
}

void Discovery::setFilter(QString owner, int mode, QString scale) {
    owner = owner.trimmed();
    const bool reset = owner != author || policy != mode || scale != selectedScale;
    selectedScale = scale;
    author = owner;
    policy = mode;
    if (reset) cancelPaging();
    updateView(reset);
}

void Discovery::setScrolling(bool moving) {
    scrolling = moving;
    if (!moving && deferred) updateView(false);
}

void Discovery::syncResults() {
    if (publishing) return;
    // README checks can insert rows above the viewport. Coalesce those changes
    // until motion settles, including checks that finish between ranking pages.
    if (scrolling && rows.size() == total) deferred = true;
    else updateView(false);
}

void Discovery::publish(bool switching) {
    // Both catalogs forward these signals to their own search listeners.
    // Keep the model current before notification and avoid syncing it twice.
    QScopedValueRollback<bool> guard(publishing, true);
    updateView(false, scrolling && !switching && !rankings[latest].replace);
    if (switching) emit reset();
    else emit loaded();
}

void Discovery::updateView(bool reset, bool tailOnly) {
    // During motion only process the incoming page. No index above the
    // viewport changes. Reconcile earlier matches and authors once at rest.
    deferred = tailOnly;
    QList<int> next;
    QSet<QString> names, sizes;
    int matches = tailOnly ? scoped : 0;
    int pending = tailOnly ? unchecked : 0;
    int errors = tailOnly ? failed : 0;
    for (int i = tailOnly ? total : 0; i < rows.size(); ++i) {
        const auto item = rows.at(i).toMap();
        const auto repo = item.value("repo").toString();
        const auto name = repo.section('/',0,0);
        // Old search snapshots do not contain the parsed scale yet.
        const auto scale = item.contains("parameterScale") ? item.value("parameterScale").toString() : parameterScale(repo);
        if (!tailOnly) {
            names.insert(name);
            if (!scale.isEmpty()) sizes.insert(scale);
        }
        if (!author.isEmpty() && author.compare(name, Qt::CaseInsensitive)) continue;
        if (!selectedScale.isEmpty() && (selectedScale == "unknown" ? !scale.isEmpty() : scale != selectedScale)) continue;
        ++matches;
        const bool marked = !item.value("marker").toString().isEmpty();
        const bool checked = item.value("checked").toBool();
        const bool error = item.value("failed").toBool();
        pending += !checked && !marked && !error;
        errors += error;
        if (!policy || (policy == 1 ? marked : checked && !marked)) next << i;
    }

    // Pages append to the source. README completions can insert matches between
    // existing cards. Neither operation should reset GridView or stop a flick.
    if (!tailOnly && !reset) {
        int pos = 0;
        for (int i = 0; i < positions.size(); ++i) {
            while (pos < next.size() && next.at(pos) < positions.at(i)) ++pos;
            if (pos == next.size() || next.at(pos) != positions.at(i) ||
                shown.at(i).toMap().value("repo") != rows.at(positions.at(i)).toMap().value("repo")) {
                reset = true;
                break;
            }
        }
    }
    if (tailOnly) {
        if (!next.isEmpty()) {
            beginInsertRows({}, shown.size(), shown.size() + next.size() - 1);
            positions += next;
            for (int i : std::as_const(next)) shown << rows.at(i);
            endInsertRows();
        }
    } else if (reset) {
        beginResetModel();
        positions = next;
        shown.clear();
        for (int i : std::as_const(positions)) shown << rows.at(i);
        endResetModel();
    } else {
        for (int i = 0; i < next.size();) {
            if (i < positions.size() && next.at(i) == positions.at(i)) {
                const auto &row = rows.at(next.at(i));
                if (shown.at(i) != row) {
                    shown[i] = row;
                    emit dataChanged(index(i), index(i), {Qt::UserRole});
                }
                ++i;
                continue;
            }
            int end = i + 1;
            while (end < next.size() && (i == positions.size() || next.at(end) != positions.at(i))) ++end;
            beginInsertRows({},i,end-1);
            for (; i < end; ++i) {
                positions.insert(i,next.at(i));
                shown.insert(i,rows.at(next.at(i)));
            }
            endInsertRows();
        }
    }
    if (matches != scoped || pending != unchecked || errors != failed || total != rows.size()) {
        scoped = matches;
        unchecked = pending;
        failed = errors;
        total = rows.size();
        emit countsChanged();
    }
    if (tailOnly) return;
    if (selectedScale.endsWith('B')) sizes.insert(selectedScale);
    auto sorted = sizes.values();
    std::sort(sorted.begin(), sorted.end(), [](const QString &a, const QString &b) {
        return a.chopped(1).toDouble() < b.chopped(1).toDouble();
    });
    if (availableScales != sorted) {
        availableScales = sorted;
        emit scalesChanged();
    }
    if (names.size() != owners.size() || reset ||
        !std::all_of(owners.cbegin(),owners.cend(),[&](const QString &s){ return names.contains(s); })) {
        owners = names.values();
        owners.sort(Qt::CaseInsensitive);
        emit authorsChanged();
    }
}

void Discovery::loadPicks(bool directories) {
    QFile file(images ? ":/resources/image-recommendations.json" : ":/resources/language-recommendations.json");
    if (!file.open(QIODevice::ReadOnly)) return;
    QSet<QString> seen;
    for (auto v : QJsonDocument::fromJson(file.readAll()).array()) {
        const auto obj = v.toObject();
        const auto id = obj["repo"].toString();
        if (!safeRepo(id) || seen.contains(id) || obj["title"].toString().isEmpty() ||
            (obj["directory"].toBool() && !directories)) continue;
        auto item = obj.toVariantMap();
        cards.annotate(item, obj, obj["tags"].toVariant().toStringList());
        picks << item;
        seen.insert(id);
    }
}

// The catalog also uses rows for text searches. Preserve in-place README annotations
// before handing that list to another ranking or to an unrelated search.
void Discovery::saveRows() {
    if (active && rankings[latest].ready) rankings[latest].items = rows;
}

void Discovery::leave() {
    rankings[latest].remaining = 0;
    versions.clearQueue();
    saveRows();
    active = false;
    emit changed();
}

void Discovery::ensure() {
    if (active && !started && rows.isEmpty()) selectOrder(false);
}

void Discovery::selectOrder(bool recent) {
    if (active && started && latest == recent) return;
    rankings[latest].remaining = 0;
    const bool entering = !active || !started;
    saveRows();
    cards.stop();
    active = started = true;
    latest = recent;
    const auto &rank = rankings[latest];
    rows = rank.items;
    emit changed();
    publish(true);
    if (!rank.ready && !rank.pending && rank.error.isEmpty()) fetch(true);
    else if (rank.ready) emit loaded();
    if (entering) versions.prime(picks);
    if (rank.ready) {
        // Searching clears the prefetch queue. Resume any unfinished ranking entries
        // without treating an older cached ranking as a new revision announcement.
        for (int i = qMin(24, int(shown.size())) - 1; i >= 0; --i)
            versions.warm(shown.at(i).toMap().value("repo").toString());
    }
}

void Discovery::refresh() {
    if (active && !loading()) fetch(true);
}

void Discovery::cancelPaging() {
    auto &rank = rankings[latest];
    rank.remaining = 0;
    if (!active || rank.replace || !rank.pending || publishing) return;
    auto *reply = std::exchange(rank.pending, nullptr);
    reply->disconnect(this);
    reply->abort();
    reply->deleteLater();
    emit changed();
}

void Discovery::next(int screenSize) {
    if (!active || loading() || (!more() && error().isEmpty())) return;
    auto &rank = rankings[latest];
    const bool replace = !error().isEmpty() && rank.replace;
    // Bound sparse-filter scans, even if the upstream keeps advertising cursors.
    rank.target = (policy || !author.isEmpty() || !selectedScale.isEmpty()) ? qMax(1, screenSize) : 24;
    rank.remaining = replace ? 0 : (policy == 1 && author.isEmpty() ? 11 : 4);
    rank.startRow = rows.size();
    fetch(replace);
}

void Discovery::fetch(bool replace) {
    auto &rank = rankings[latest];
    rank.replace = replace;
    QUrl url(endpoint);
    QUrlQuery query;
    query.addQueryItem("filter", images ? "text-to-image" : "gguf");
    query.addQueryItem("sort", latest ? "lastModified" : "downloads");
    query.addQueryItem("direction", "-1");
    // Marked models are sparse. Batch metadata reads, keeping initial loads small.
    const bool sparse = !replace && (policy == 1 || !selectedScale.isEmpty()) && author.isEmpty();
    query.addQueryItem("limit", sparse ? "96" : "24");
    for (const auto *field : {"sha", "downloads", "tags", "lastModified"})
        query.addQueryItem("expand[]", field);
    if (!replace) query.addQueryItem("cursor", rank.cursor);
    url.setQuery(query);
    QNetworkRequest req(url);
    req.setTransferTimeout(18000);
    req.setRawHeader("User-Agent", "LLM-Studio");
    rank.error.clear();
    rank.pending = network.get(req);
    connect(rank.pending, &QNetworkReply::finished, this, [this, recent = latest, replace] {
        // A background response can fill its own cache, never the other tab or a search.
        auto &rank = rankings[recent];
        const bool visible = active && recent == latest;
        auto *reply = rank.pending;
        reply->deleteLater();
        const auto data = reply->error() ? QJsonDocument{} : QJsonDocument::fromJson(reply->readAll());
        if (reply->error() || !data.isArray()) {
            rank.pending = nullptr;
            rank.error = replace && rank.ready ? "刷新失败，已保留原列表" : "暂时无法加载，检查网络后重试";
            if (visible) emit changed();
            return;
        }
        // The mirror can return a link to a different host. Only reuse its opaque cursor.
        static const QRegularExpression link(R"re(<([^>]+)>\s*;\s*rel="?next"?)re",
                                             QRegularExpression::CaseInsensitiveOption);
        const auto nextUrl = QUrl(link.match(QString::fromLatin1(reply->rawHeader("Link"))).captured(1));
        const auto token = QUrlQuery(nextUrl).queryItemValue("cursor", QUrl::FullyEncoded);
        if (replace) {
            if (visible) cards.stop();
            rank.items.clear();
            rank.visited.clear();
            rank.cursor.clear();
            rank.updated = QTime::currentTime();
            rank.ready = true;
        } else if (visible) {
            saveRows();
        }
        rank.visited.insert(rank.cursor);
        rank.cursor = rank.visited.contains(token) || data.array().isEmpty() ? QString() : token;

        QSet<QString> seen;
        for (const auto &row : std::as_const(rank.items))
            seen.insert(row.toMap()["repo"].toString().toLower());
        List page;
        for (const auto &v : data.array()) {
            const auto obj = v.toObject();
            const auto id = obj["id"].toString();
            if (!safeRepo(id) || seen.contains(id.toLower())) continue;
            const auto tags = obj["tags"].toVariant().toStringList();
            const bool gguf = tags.contains("gguf", Qt::CaseInsensitive) || id.contains("gguf", Qt::CaseInsensitive);
            if (!images && !gguf) continue;
            seen.insert(id.toLower());
            Map item{{"repo", id}, {"downloads", obj["downloads"].toInteger()},
                     {"modified", obj["lastModified"].toString().left(10)}};
            if (images)
                item["kind"] = tags.contains("lora") ? "LoRA" : gguf ? "GGUF" :
                               tags.contains("safetensors") ? "Safetensors" : "模型仓库";
            else
                item["family"] = family(id);
            cards.annotate(item, obj, tags);
            page << item;
        }
        rank.items += page;
        if (!visible) {
            rank.pending = nullptr;
            return;
        }
        rows = rank.items;
        // Observe revisions for every repository, but avoid fetching large
        // manifests for hundreds of filtered-out candidates during one click.
        const int first = rows.size() - page.size();
        for (const auto &v : std::as_const(page)) {
            const auto item = v.toMap();
            versions.observe(item.value("repo").toString(), item.value("cardRevision").toString());
        }
        publish(false);
        rank.pending = nullptr;
        if (!active || latest != recent) return;
        const auto begin = std::lower_bound(positions.cbegin(), positions.cend(), first);
        versions.prime(shown.mid(begin - positions.cbegin()));
        // Count new visible matches only. Earlier README results may have
        // arrived during the request and must not consume this page budget.
        const auto firstNew = std::lower_bound(positions.cbegin(), positions.cend(), rank.startRow);
        if (!replace && rank.remaining > 0 && rows.size() - rank.startRow < 288 &&
            positions.cend() - firstNew < rank.target && more()) {
            --rank.remaining;
            fetch(false);
            return;
        }
        rank.remaining = 0;
        emit changed();
    });
    emit changed();
}

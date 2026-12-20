#include "Discovery.h"

using namespace Data;

Discovery::Discovery(bool images, List &rows, ModelCards &cards)
    : images(images), rows(rows), cards(cards) {}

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
    const bool entering = !active || !started;
    saveRows();
    cards.stop();
    active = started = true;
    latest = recent;
    const auto &rank = rankings[latest];
    rows = rank.items;
    emit changed();
    emit reset();
    if (!rank.ready && !rank.pending && rank.error.isEmpty()) fetch(true);
    else if (rank.ready) emit loaded();
    if (entering) {
        versions.prime(picks);
        // Searching clears the prefetch queue. Resume any unfinished ranking entries
        // without treating an older cached ranking as a new revision announcement.
        for (int i = qMin(24, int(rows.size())) - 1; i >= 0; --i)
            versions.warm(rows.at(i).toMap().value("repo").toString());
    }
}

void Discovery::refresh() {
    if (active && !loading()) fetch(true);
}

void Discovery::next() {
    if (active && !loading() && (more() || !error().isEmpty()))
        fetch(!error().isEmpty() && rankings[latest].replace);
}

void Discovery::fetch(bool replace) {
    auto &rank = rankings[latest];
    rank.replace = replace;
    QUrl url(endpoint);
    QUrlQuery query;
    query.addQueryItem("filter", images ? "text-to-image" : "gguf");
    query.addQueryItem("sort", latest ? "lastModified" : "downloads");
    query.addQueryItem("direction", "-1");
    query.addQueryItem("limit", "24");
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
        auto *reply = std::exchange(rank.pending, nullptr);
        reply->deleteLater();
        const auto data = QJsonDocument::fromJson(reply->readAll());
        if (reply->error() || !data.isArray()) {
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
            emit appending();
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
        if (active) versions.prime(page);
        if (!visible) return;
        rows = rank.items;
        emit changed();
        emit loaded();
    });
    emit changed();
}

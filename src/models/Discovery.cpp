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

void Discovery::cancel() {
    if (auto *reply = std::exchange(pending, nullptr)) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    cursor.clear();
    visited.clear();
    error.clear();
}

void Discovery::leave() {
    cancel();
    active = false;
    emit changed();
}

void Discovery::ensure() {
    if (active && !started && rows.isEmpty()) refresh(false);
}

void Discovery::refresh(bool recent) {
    cancel();
    cards.stop();
    active = started = true;
    latest = recent;
    rows.clear();
    emit reset();
    fetch();
}

void Discovery::next() {
    if (active && !loading() && (more() || !error.isEmpty())) fetch();
}

void Discovery::fetch() {
    QUrl url(endpoint);
    QUrlQuery query;
    query.addQueryItem("filter", images ? "text-to-image" : "gguf");
    query.addQueryItem("sort", latest ? "lastModified" : "downloads");
    query.addQueryItem("direction", "-1");
    query.addQueryItem("limit", "24");
    if (more()) query.addQueryItem("cursor", cursor);
    url.setQuery(query);
    QNetworkRequest req(url);
    req.setTransferTimeout(18000);
    req.setRawHeader("User-Agent", "LLM-Studio");
    error.clear();
    pending = network.get(req);
    connect(pending, &QNetworkReply::finished, this, [this, reply = pending] {
        reply->deleteLater();
        pending = nullptr;
        const auto data = QJsonDocument::fromJson(reply->readAll());
        if (reply->error() || !data.isArray()) {
            error = "暂时无法加载，检查网络后重试";
            emit changed();
            return;
        }
        // The mirror can return a link to a different host. Only reuse its opaque cursor.
        static const QRegularExpression link(R"re(<([^>]+)>\s*;\s*rel="?next"?)re",
                                             QRegularExpression::CaseInsensitiveOption);
        const auto nextUrl = QUrl(link.match(QString::fromLatin1(reply->rawHeader("Link"))).captured(1));
        const auto token = QUrlQuery(nextUrl).queryItemValue("cursor", QUrl::FullyEncoded);
        visited.insert(cursor);
        cursor = visited.contains(token) || data.array().isEmpty() ? QString() : token;

        QSet<QString> seen;
        for (const auto &row : std::as_const(rows))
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
        if (!rows.isEmpty()) emit appending();
        rows += page;
        emit changed();
        emit loaded();
    });
    emit changed();
}

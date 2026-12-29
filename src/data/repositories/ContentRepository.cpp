// SPDX-License-Identifier: GPL-3.0-or-later
#include "repositories/ContentRepository.h"

#include "JsonHelpers.h"
#include "core/VaultStore.h"

#include <QJsonArray>
#include <QJsonObject>

#include <algorithm>

namespace moodboost {

namespace {

constexpr const char* kCacheCollection = "cachedContent";
constexpr const char* kHistoryCollection = "contentHistory";
constexpr qint64 kCacheTtlMs = 30LL * 24LL * 3600LL * 1000LL;

CachedContentItem cachedFromJson(const QJsonObject& obj)
{
    CachedContentItem item;
    item.identifier = jsonutil::string(obj, "identifier");
    item.title = jsonutil::string(obj, "title");
    item.description = jsonutil::string(obj, "description");
    item.mediaType = jsonutil::string(obj, "mediaType", QStringLiteral("audio"));
    item.category = jsonutil::string(obj, "category");
    item.mediaUrl = jsonutil::string(obj, "mediaUrl");
    item.runtimeSec = jsonutil::optionalInt(obj, "runtimeSec");
    item.licenseUrl = jsonutil::string(obj, "licenseUrl");
    item.isFavorite = jsonutil::boolean(obj, "isFavorite");
    item.cachedAt = jsonutil::int64(obj, "cachedAt");
    item.expiresAt = jsonutil::optionalInt64(obj, "expiresAt");
    return item;
}

QJsonObject cachedToJson(const CachedContentItem& item)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("identifier"), item.identifier);
    obj.insert(QStringLiteral("title"), item.title);
    obj.insert(QStringLiteral("description"), item.description);
    obj.insert(QStringLiteral("mediaType"), item.mediaType);
    obj.insert(QStringLiteral("category"), item.category);
    obj.insert(QStringLiteral("mediaUrl"), item.mediaUrl);
    obj.insert(QStringLiteral("runtimeSec"), jsonutil::optionalIntValue(item.runtimeSec));
    obj.insert(QStringLiteral("licenseUrl"), item.licenseUrl);
    obj.insert(QStringLiteral("isFavorite"), item.isFavorite);
    obj.insert(QStringLiteral("cachedAt"), item.cachedAt);
    obj.insert(QStringLiteral("expiresAt"), jsonutil::optionalInt64Value(item.expiresAt));
    return obj;
}

void prepareUpsert(CachedContentItem& item)
{
    if (item.cachedAt == 0) {
        item.cachedAt = currentUtcMs();
    }
    item.mediaType = ContentRepository::normalizeMediaType(item.mediaType);
    if (item.isFavorite) {
        item.expiresAt = std::nullopt;
    } else {
        item.expiresAt = item.cachedAt + kCacheTtlMs;
    }
}

void upsertItem(QJsonArray& items, CachedContentItem item)
{
    if (item.identifier.trimmed().isEmpty()) {
        return;
    }
    prepareUpsert(item);
    for (qsizetype i = 0; i < items.size(); ++i) {
        if (jsonutil::string(items.at(i).toObject(), "identifier") == item.identifier) {
            items.replace(i, cachedToJson(item));
            return;
        }
    }
    items.append(cachedToJson(item));
}

} // namespace

ContentRepository::ContentRepository(VaultStore& store, QObject* parent)
    : QObject(parent)
    , m_store(store) {}

QString ContentRepository::normalizeMediaType(const QString& rawMediaType) {
    const QString mt = rawMediaType.trimmed().toLower();
    if (mt == QLatin1String("texts") || mt == QLatin1String("text")
        || mt == QLatin1String("book") || mt == QLatin1String("books")
        || mt == QLatin1String("quotes")) {
        return QStringLiteral("texts");
    }
    if (mt == QLatin1String("movies") || mt == QLatin1String("movie")
        || mt == QLatin1String("video") || mt == QLatin1String("videos")) {
        return QStringLiteral("movies");
    }
    return QStringLiteral("audio");
}

bool ContentRepository::upsertCachedContent(CachedContentItem item) {
    if (!m_store.isOpen() || item.identifier.trimmed().isEmpty()) {
        return false;
    }
    QJsonArray items = m_store.array(QLatin1String(kCacheCollection));
    upsertItem(items, item);
    m_store.setArray(QLatin1String(kCacheCollection), items);
    emit contentCacheChanged();
    return true;
}

bool ContentRepository::upsertCachedBatch(QVector<CachedContentItem> items) {
    if (!m_store.isOpen() || items.isEmpty()) {
        return false;
    }
    QJsonArray cached = m_store.array(QLatin1String(kCacheCollection));
    int written = 0;
    for (CachedContentItem& item : items) {
        if (item.identifier.trimmed().isEmpty()) {
            continue;
        }
        upsertItem(cached, item);
        ++written;
    }
    if (written > 0) {
        m_store.setArray(QLatin1String(kCacheCollection), cached);
        emit contentCacheChanged();
    }
    return written > 0;
}

bool ContentRepository::setFavorite(const QString& identifier, bool favorite) {
    if (!m_store.isOpen() || identifier.isEmpty()) {
        return false;
    }
    QJsonArray items = m_store.array(QLatin1String(kCacheCollection));
    for (qsizetype i = 0; i < items.size(); ++i) {
        QJsonObject obj = items.at(i).toObject();
        if (jsonutil::string(obj, "identifier") != identifier) {
            continue;
        }
        obj.insert(QStringLiteral("isFavorite"), favorite);
        obj.insert(QStringLiteral("expiresAt"),
                   favorite ? QJsonValue(QJsonValue::Null)
                            : QJsonValue(static_cast<double>(currentUtcMs() + kCacheTtlMs)));
        items.replace(i, obj);
        m_store.setArray(QLatin1String(kCacheCollection), items);
        emit contentCacheChanged();
        return true;
    }
    return false;
}

bool ContentRepository::isFavorite(const QString& identifier) const {
    if (!m_store.isOpen() || identifier.isEmpty()) {
        return false;
    }
    const QJsonArray items = m_store.array(QLatin1String(kCacheCollection));
    for (const QJsonValue& value : items) {
        const QJsonObject obj = value.toObject();
        if (jsonutil::string(obj, "identifier") == identifier) {
            return jsonutil::boolean(obj, "isFavorite");
        }
    }
    return false;
}

std::optional<CachedContentItem> ContentRepository::findCached(const QString& identifier) const {
    if (!m_store.isOpen() || identifier.isEmpty()) {
        return std::nullopt;
    }
    const QJsonArray items = m_store.array(QLatin1String(kCacheCollection));
    for (const QJsonValue& value : items) {
        const QJsonObject obj = value.toObject();
        if (jsonutil::string(obj, "identifier") == identifier) {
            return cachedFromJson(obj);
        }
    }
    return std::nullopt;
}

QVector<CachedContentItem> ContentRepository::fetchAllCached(bool favoritesOnly) const {
    if (!m_store.isOpen()) {
        return {};
    }
    const QJsonArray items = m_store.array(QLatin1String(kCacheCollection));
    QVector<CachedContentItem> result;
    result.reserve(items.size());
    for (const QJsonValue& value : items) {
        const CachedContentItem item = cachedFromJson(value.toObject());
        if (!favoritesOnly || item.isFavorite) {
            result.append(item);
        }
    }
    std::sort(result.begin(), result.end(), [](const CachedContentItem& a, const CachedContentItem& b) {
        if (a.isFavorite != b.isFavorite) {
            return a.isFavorite;
        }
        if (a.cachedAt != b.cachedAt) {
            return a.cachedAt > b.cachedAt;
        }
        return a.identifier < b.identifier;
    });
    return result;
}

int ContentRepository::purgeExpired(qint64 nowUtcMs) {
    if (!m_store.isOpen()) {
        return 0;
    }
    const QJsonArray items = m_store.array(QLatin1String(kCacheCollection));
    QJsonArray kept;
    int removed = 0;
    for (const QJsonValue& value : items) {
        const CachedContentItem item = cachedFromJson(value.toObject());
        if (!item.isFavorite && item.expiresAt.has_value() && *item.expiresAt <= nowUtcMs) {
            ++removed;
            continue;
        }
        kept.append(value);
    }
    if (removed > 0) {
        m_store.setArray(QLatin1String(kCacheCollection), kept);
        emit contentCacheChanged();
    }
    return removed;
}

void ContentRepository::recordView(const QString& /*source*/, const QString& contentRef, qint64 viewedAtMs) {
    if (!m_store.isOpen() || contentRef.isEmpty()) {
        return;
    }
    QJsonArray history = m_store.array(QLatin1String(kHistoryCollection));
    QJsonObject entry;
    entry.insert(QStringLiteral("id"), m_store.nextId(QLatin1String(kHistoryCollection)));
    entry.insert(QStringLiteral("source"), QStringLiteral("ia"));
    entry.insert(QStringLiteral("contentRef"), contentRef);
    entry.insert(QStringLiteral("viewedAt"), viewedAtMs);
    history.append(entry);
    m_store.setArray(QLatin1String(kHistoryCollection), history);
}

QSet<QString> ContentRepository::recentlyViewedRefs(const QString& /*source*/, int days, qint64 nowUtcMs) const {
    if (!m_store.isOpen() || days <= 0) {
        return {};
    }
    const qint64 cutoffMs = nowUtcMs - static_cast<qint64>(days) * 24LL * 3600LL * 1000LL;
    QSet<QString> refs;
    const QJsonArray history = m_store.array(QLatin1String(kHistoryCollection));
    for (const QJsonValue& value : history) {
        const QJsonObject obj = value.toObject();
        if (jsonutil::string(obj, "source") == QLatin1String("ia")
            && jsonutil::int64(obj, "viewedAt") >= cutoffMs) {
            refs.insert(jsonutil::string(obj, "contentRef"));
        }
    }
    return refs;
}

} // namespace moodboost

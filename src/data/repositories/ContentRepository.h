// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/Types.h"

#include <QObject>
#include <QSet>
#include <QString>
#include <QVector>
#include <optional>

namespace moodboost {

class VaultStore;

class ContentRepository : public QObject {
    Q_OBJECT

public:
    explicit ContentRepository(VaultStore& store, QObject* parent = nullptr);

    /// Normalizes any Archive media type to `'texts'`, `'audio'`, or `'movies'`.
    static QString normalizeMediaType(const QString& rawMediaType);

    /// Upserts an Internet Archive metadata record; non-favorites expire after 30 days.
    bool upsertCachedContent(CachedContentItem item);

    /// Upserts multiple Internet Archive metadata records in one document update.
    bool upsertCachedBatch(QVector<CachedContentItem> items);

    bool setFavorite(const QString& identifier, bool favorite);
    bool isFavorite(const QString& identifier) const;
    std::optional<CachedContentItem> findCached(const QString& identifier) const;
    QVector<CachedContentItem> fetchAllCached(bool favoritesOnly = false) const;

    /// Purges expired (`expiresAt <= nowUtcMs` and `!isFavorite`) entries.
    int purgeExpired(qint64 nowUtcMs = currentUtcMs());

    /// Records a view in `contentHistory` (`source`: "ia").
    void recordView(const QString& source, const QString& contentRef, qint64 viewedAtMs = currentUtcMs());

    /// Returns set of `contentRef` IDs viewed within the last `days` days.
    QSet<QString> recentlyViewedRefs(const QString& source, int days = 7, qint64 nowUtcMs = currentUtcMs()) const;

signals:
    void contentCacheChanged();

private:
    VaultStore& m_store;
};

} // namespace moodboost

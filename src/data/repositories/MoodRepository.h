// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/Types.h"

#include <QDate>
#include <QMap>
#include <QObject>
#include <QString>
#include <QVector>
#include <optional>

namespace moodboost {

class VaultStore;

class MoodRepository : public QObject {
    Q_OBJECT

public:
    explicit MoodRepository(VaultStore& store, QObject* parent = nullptr);

    /// Inserts a mood entry (copies valence from MoodDefinition if not overridden, sets UTC ms & tz_offset_min if 0).
    /// Emits `moodLogged` and `moodsChanged`.
    qint64 insert(MoodEntry entry);

    /// Updates mood_key, valence, and note of an existing entry. Emits `moodsChanged`.
    bool update(qint64 id, const QString& moodKey, int valence, const QString& note);

    /// Saves or clears an AI reflection on an existing entry. Emits `moodsChanged`.
    bool saveReflection(qint64 id, const QString& reflection);

    /// Deletes an entry by id. Emits `moodsChanged`.
    bool remove(qint64 id);

    std::optional<MoodEntry> findById(qint64 id) const;
    std::optional<MoodEntry> latest() const;

    int totalCount() const;
    QVector<MoodEntry> fetchPage(int limit, int offset) const;
    QVector<MoodEntry> fetchAll() const;

    /// Distribution counts keyed by `mood_key` for MoodPieChart.
    QMap<QString, int> distributionByMoodKey() const;

    /// Daily average valence points for the last `days` local calendar days ending at `endLocalDate`.
    QVector<DailyValencePoint> dailyAverageValence(const QDate& endLocalDate, int days = 7) const;

    /// Returns ordered distinct local calendar dates (ascending) with >= 1 logged mood entry.
    QVector<QDate> distinctLoggedLocalDatesAsc() const;

    /// Gentle check-in trigger: daily average valence <= threshold on 3 consecutive logged days (most recent 3).
    bool hasThreeConsecutiveLowValenceLoggedDays(double threshold = -1.5) const;

signals:
    void moodLogged(const moodboost::MoodEntry& entry);
    void moodsChanged();

private:
    QVector<MoodEntry> sortedDescending(const QVector<MoodEntry>& entries) const;

    VaultStore& m_store;
};

} // namespace moodboost

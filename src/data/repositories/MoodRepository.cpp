// SPDX-License-Identifier: GPL-3.0-or-later
#include "repositories/MoodRepository.h"

#include "JsonHelpers.h"
#include "core/VaultStore.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QTime>
#include <QTimeZone>

#include <algorithm>
#include <map>
#include <set>

namespace moodboost {

namespace {

constexpr const char* kCollection = "moods";

MoodEntry moodFromJson(const QJsonObject& obj)
{
    MoodEntry entry;
    entry.id = jsonutil::int64(obj, "id");
    entry.moodKey = jsonutil::string(obj, "moodKey");
    entry.valence = jsonutil::integer(obj, "valence");
    entry.reflection = jsonutil::string(obj, "reflection");
    entry.note = jsonutil::string(obj, "note");
    entry.createdAt = jsonutil::int64(obj, "createdAt");
    entry.tzOffsetMin = jsonutil::integer(obj, "tzOffsetMin");
    return entry;
}

QJsonObject moodToJson(const MoodEntry& entry)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("id"), entry.id);
    obj.insert(QStringLiteral("moodKey"), entry.moodKey);
    obj.insert(QStringLiteral("valence"), entry.valence);
    obj.insert(QStringLiteral("reflection"), entry.reflection);
    obj.insert(QStringLiteral("note"), entry.note);
    obj.insert(QStringLiteral("createdAt"), entry.createdAt);
    obj.insert(QStringLiteral("tzOffsetMin"), entry.tzOffsetMin);
    return obj;
}

} // namespace

MoodRepository::MoodRepository(VaultStore& store, QObject* parent)
    : QObject(parent)
    , m_store(store) {}

QVector<MoodEntry> MoodRepository::sortedDescending(const QVector<MoodEntry>& entries) const
{
    QVector<MoodEntry> sorted = entries;
    std::sort(sorted.begin(), sorted.end(), [](const MoodEntry& a, const MoodEntry& b) {
        if (a.createdAt != b.createdAt) {
            return a.createdAt > b.createdAt;
        }
        return a.id > b.id;
    });
    return sorted;
}

qint64 MoodRepository::insert(MoodEntry entry)
{
    if (!m_store.isOpen()) {
        return 0;
    }

    if (entry.createdAt == 0) {
        entry.createdAt = currentUtcMs();
        entry.tzOffsetMin = currentTzOffsetMinutes();
    }

    if (const auto def = findMoodDefinition(entry.moodKey)) {
        if (entry.valence == 0 && def->valence != 0) {
            entry.valence = def->valence;
        } else if (entry.valence < -2 || entry.valence > 2) {
            entry.valence = std::clamp(entry.valence, -2, 2);
        }
    } else {
        entry.valence = std::clamp(entry.valence, -2, 2);
    }

    QJsonArray items = m_store.array(QLatin1String(kCollection));
    entry.id = m_store.nextId(QLatin1String(kCollection));
    items.append(moodToJson(entry));
    m_store.setArray(QLatin1String(kCollection), items);

    emit moodLogged(entry);
    emit moodsChanged();
    return entry.id;
}

bool MoodRepository::update(qint64 id, const QString& moodKey, int valence, const QString& note)
{
    if (!m_store.isOpen() || id <= 0) {
        return false;
    }

    QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (qsizetype i = 0; i < items.size(); ++i) {
        QJsonObject obj = items.at(i).toObject();
        if (jsonutil::int64(obj, "id") != id) {
            continue;
        }
        obj.insert(QStringLiteral("moodKey"), moodKey);
        obj.insert(QStringLiteral("valence"), std::clamp(valence, -2, 2));
        obj.insert(QStringLiteral("note"), note);
        items.replace(i, obj);
        m_store.setArray(QLatin1String(kCollection), items);
        emit moodsChanged();
        return true;
    }
    return false;
}

bool MoodRepository::saveReflection(qint64 id, const QString& reflection)
{
    if (!m_store.isOpen() || id <= 0) {
        return false;
    }

    QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (qsizetype i = 0; i < items.size(); ++i) {
        QJsonObject obj = items.at(i).toObject();
        if (jsonutil::int64(obj, "id") != id) {
            continue;
        }
        obj.insert(QStringLiteral("reflection"), reflection);
        items.replace(i, obj);
        m_store.setArray(QLatin1String(kCollection), items);
        emit moodsChanged();
        return true;
    }
    return false;
}

bool MoodRepository::remove(qint64 id)
{
    if (!m_store.isOpen() || id <= 0) {
        return false;
    }

    QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (qsizetype i = 0; i < items.size(); ++i) {
        if (jsonutil::int64(items.at(i).toObject(), "id") == id) {
            items.removeAt(i);
            m_store.setArray(QLatin1String(kCollection), items);
            emit moodsChanged();
            return true;
        }
    }
    return false;
}

std::optional<MoodEntry> MoodRepository::findById(qint64 id) const
{
    if (!m_store.isOpen() || id <= 0) {
        return std::nullopt;
    }
    const QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (const QJsonValue& value : items) {
        const QJsonObject obj = value.toObject();
        if (jsonutil::int64(obj, "id") == id) {
            return moodFromJson(obj);
        }
    }
    return std::nullopt;
}

std::optional<MoodEntry> MoodRepository::latest() const
{
    const QVector<MoodEntry> sorted = sortedDescending(fetchAll());
    if (sorted.isEmpty()) {
        return std::nullopt;
    }
    return sorted.first();
}

int MoodRepository::totalCount() const
{
    if (!m_store.isOpen()) {
        return 0;
    }
    return static_cast<int>(m_store.array(QLatin1String(kCollection)).size());
}

QVector<MoodEntry> MoodRepository::fetchAll() const
{
    if (!m_store.isOpen()) {
        return {};
    }
    const QJsonArray items = m_store.array(QLatin1String(kCollection));
    QVector<MoodEntry> result;
    result.reserve(items.size());
    for (const QJsonValue& value : items) {
        result.append(moodFromJson(value.toObject()));
    }
    return sortedDescending(result);
}

QVector<MoodEntry> MoodRepository::fetchPage(int limit, int offset) const
{
    if (!m_store.isOpen() || limit <= 0 || offset < 0) {
        return {};
    }
    const QVector<MoodEntry> all = fetchAll();
    if (offset >= all.size()) {
        return {};
    }
    const int end = std::min<int>(all.size(), offset + limit);
    return all.mid(offset, end - offset);
}

QMap<QString, int> MoodRepository::distributionByMoodKey() const
{
    QMap<QString, int> dist;
    if (!m_store.isOpen()) {
        return dist;
    }
    const QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (const QJsonValue& value : items) {
        const QString key = jsonutil::string(value.toObject(), "moodKey");
        dist.insert(key, dist.value(key) + 1);
    }
    return dist;
}

QVector<DailyValencePoint> MoodRepository::dailyAverageValence(const QDate& endLocalDate, int days) const
{
    if (!m_store.isOpen() || !endLocalDate.isValid() || days <= 0) {
        return {};
    }

    const QDate startDate = endLocalDate.addDays(-(days - 1));
    struct DayAccum {
        double sum = 0.0;
        int count = 0;
    };
    QMap<QDate, DayAccum> byDate;

    const QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (const QJsonValue& value : items) {
        const QJsonObject obj = value.toObject();
        const QDate localDate = utcMsToLocalDate(jsonutil::int64(obj, "createdAt"),
                                                 jsonutil::integer(obj, "tzOffsetMin"));
        if (localDate >= startDate && localDate <= endLocalDate) {
            auto& acc = byDate[localDate];
            acc.sum += static_cast<double>(jsonutil::integer(obj, "valence"));
            acc.count += 1;
        }
    }

    QVector<DailyValencePoint> points;
    points.reserve(days);
    for (int i = 0; i < days; ++i) {
        const QDate d = startDate.addDays(i);
        DailyValencePoint pt;
        pt.date = d;
        const auto it = byDate.constFind(d);
        if (it != byDate.constEnd() && it->count > 0) {
            pt.hasEntries = true;
            pt.entryCount = it->count;
            pt.averageValence = it->sum / static_cast<double>(it->count);
        }
        points.append(pt);
    }
    return points;
}

QVector<QDate> MoodRepository::distinctLoggedLocalDatesAsc() const
{
    if (!m_store.isOpen()) {
        return {};
    }
    std::set<QDate> uniqueDates;
    const QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (const QJsonValue& value : items) {
        const QJsonObject obj = value.toObject();
        const QDate localDate = utcMsToLocalDate(jsonutil::int64(obj, "createdAt"),
                                                 jsonutil::integer(obj, "tzOffsetMin"));
        if (localDate.isValid()) {
            uniqueDates.insert(localDate);
        }
    }
    QVector<QDate> dates;
    dates.reserve(static_cast<int>(uniqueDates.size()));
    for (const QDate& d : uniqueDates) {
        dates.append(d);
    }
    return dates;
}

bool MoodRepository::hasThreeConsecutiveLowValenceLoggedDays(double threshold) const
{
    if (!m_store.isOpen()) {
        return false;
    }

    struct DayAccum {
        double sum = 0.0;
        int count = 0;
    };
    std::map<QDate, DayAccum> byDate;

    const QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (const QJsonValue& value : items) {
        const QJsonObject obj = value.toObject();
        const QDate localDate = utcMsToLocalDate(jsonutil::int64(obj, "createdAt"),
                                                 jsonutil::integer(obj, "tzOffsetMin"));
        if (localDate.isValid()) {
            auto& acc = byDate[localDate];
            acc.sum += static_cast<double>(jsonutil::integer(obj, "valence"));
            acc.count += 1;
        }
    }

    if (byDate.size() < 3) {
        return false;
    }

    auto it = std::prev(byDate.end(), 3);
    const auto& [d0, a0] = *it++;
    const auto& [d1, a1] = *it++;
    const auto& [d2, a2] = *it;

    if (d0.daysTo(d1) != 1 || d1.daysTo(d2) != 1) {
        return false;
    }
    const double avg0 = a0.sum / static_cast<double>(a0.count);
    const double avg1 = a1.sum / static_cast<double>(a1.count);
    const double avg2 = a2.sum / static_cast<double>(a2.count);
    return avg0 <= threshold && avg1 <= threshold && avg2 <= threshold;
}

} // namespace moodboost

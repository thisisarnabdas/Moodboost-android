// SPDX-License-Identifier: GPL-3.0-or-later
#include "repositories/GratitudeRepository.h"

#include "JsonHelpers.h"
#include "core/VaultStore.h"

#include <QJsonArray>
#include <QJsonObject>

#include <algorithm>

namespace moodboost {

namespace {

constexpr const char* kCollection = "gratitude";

GratitudeEntry gratitudeFromJson(const QJsonObject& obj)
{
    GratitudeEntry entry;
    entry.id = jsonutil::int64(obj, "id");
    entry.prompt = jsonutil::string(obj, "prompt");
    entry.response = jsonutil::string(obj, "response");
    entry.reflection = jsonutil::string(obj, "reflection");
    entry.durationSec = jsonutil::integer(obj, "durationSec");
    entry.createdAt = jsonutil::int64(obj, "createdAt");
    entry.tzOffsetMin = jsonutil::integer(obj, "tzOffsetMin");
    return entry;
}

QJsonObject gratitudeToJson(const GratitudeEntry& entry)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("id"), entry.id);
    obj.insert(QStringLiteral("prompt"), entry.prompt);
    obj.insert(QStringLiteral("response"), entry.response);
    obj.insert(QStringLiteral("reflection"), entry.reflection);
    obj.insert(QStringLiteral("durationSec"), entry.durationSec);
    obj.insert(QStringLiteral("createdAt"), entry.createdAt);
    obj.insert(QStringLiteral("tzOffsetMin"), entry.tzOffsetMin);
    return obj;
}

} // namespace

GratitudeRepository::GratitudeRepository(VaultStore& store, QObject* parent)
    : QObject(parent)
    , m_store(store) {}

qint64 GratitudeRepository::insert(GratitudeEntry entry)
{
    if (!m_store.isOpen()) {
        return 0;
    }
    if (entry.createdAt == 0) {
        entry.createdAt = currentUtcMs();
        entry.tzOffsetMin = currentTzOffsetMinutes();
    }
    QJsonArray items = m_store.array(QLatin1String(kCollection));
    entry.id = m_store.nextId(QLatin1String(kCollection));
    items.append(gratitudeToJson(entry));
    m_store.setArray(QLatin1String(kCollection), items);
    emit gratitudeEntriesChanged();
    return entry.id;
}

bool GratitudeRepository::saveReflection(qint64 id, const QString& reflection)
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
        emit gratitudeEntriesChanged();
        return true;
    }
    return false;
}

bool GratitudeRepository::remove(qint64 id)
{
    if (!m_store.isOpen() || id <= 0) {
        return false;
    }
    QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (qsizetype i = 0; i < items.size(); ++i) {
        if (jsonutil::int64(items.at(i).toObject(), "id") == id) {
            items.removeAt(i);
            m_store.setArray(QLatin1String(kCollection), items);
            emit gratitudeEntriesChanged();
            return true;
        }
    }
    return false;
}

std::optional<GratitudeEntry> GratitudeRepository::findById(qint64 id) const
{
    if (!m_store.isOpen() || id <= 0) {
        return std::nullopt;
    }
    const QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (const QJsonValue& value : items) {
        const QJsonObject obj = value.toObject();
        if (jsonutil::int64(obj, "id") == id) {
            return gratitudeFromJson(obj);
        }
    }
    return std::nullopt;
}

QVector<GratitudeEntry> GratitudeRepository::fetchAll(int limit) const
{
    if (!m_store.isOpen() || limit <= 0) {
        return {};
    }
    const QJsonArray items = m_store.array(QLatin1String(kCollection));
    QVector<GratitudeEntry> result;
    result.reserve(items.size());
    for (const QJsonValue& value : items) {
        result.append(gratitudeFromJson(value.toObject()));
    }
    std::sort(result.begin(), result.end(), [](const GratitudeEntry& a, const GratitudeEntry& b) {
        if (a.createdAt != b.createdAt) {
            return a.createdAt > b.createdAt;
        }
        return a.id > b.id;
    });
    if (result.size() > limit) {
        result.resize(limit);
    }
    return result;
}

} // namespace moodboost

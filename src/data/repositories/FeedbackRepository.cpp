// SPDX-License-Identifier: GPL-3.0-or-later
#include "repositories/FeedbackRepository.h"

#include "JsonHelpers.h"
#include "core/VaultStore.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

#include <algorithm>

namespace moodboost {

namespace {

constexpr const char* kCollection = "feedback";

FeedbackEntry feedbackFromJson(const QJsonObject& obj)
{
    FeedbackEntry entry;
    entry.id = jsonutil::int64(obj, "id");
    entry.type = jsonutil::string(obj, "type");
    entry.rating = jsonutil::integer(obj, "rating", 5);
    entry.message = jsonutil::string(obj, "message");
    entry.createdAt = jsonutil::int64(obj, "createdAt");
    return entry;
}

QJsonObject feedbackToJson(const FeedbackEntry& entry)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("id"), entry.id);
    obj.insert(QStringLiteral("type"), entry.type);
    obj.insert(QStringLiteral("rating"), entry.rating);
    obj.insert(QStringLiteral("message"), entry.message);
    obj.insert(QStringLiteral("createdAt"), entry.createdAt);
    return obj;
}

} // namespace

FeedbackRepository::FeedbackRepository(VaultStore& store, QObject* parent)
    : QObject(parent)
    , m_store(store) {}

qint64 FeedbackRepository::insert(FeedbackEntry entry)
{
    if (!m_store.isOpen()) {
        return 0;
    }
    if (entry.createdAt == 0) {
        entry.createdAt = currentUtcMs();
    }
    entry.rating = std::clamp(entry.rating, 1, 5);
    QJsonArray items = m_store.array(QLatin1String(kCollection));
    entry.id = m_store.nextId(QLatin1String(kCollection));
    items.append(feedbackToJson(entry));
    m_store.setArray(QLatin1String(kCollection), items);
    emit feedbackChanged();
    return entry.id;
}

bool FeedbackRepository::remove(qint64 id)
{
    if (!m_store.isOpen() || id <= 0) {
        return false;
    }
    QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (qsizetype i = 0; i < items.size(); ++i) {
        if (jsonutil::int64(items.at(i).toObject(), "id") == id) {
            items.removeAt(i);
            m_store.setArray(QLatin1String(kCollection), items);
            emit feedbackChanged();
            return true;
        }
    }
    return false;
}

QVector<FeedbackEntry> FeedbackRepository::fetchAll() const
{
    if (!m_store.isOpen()) {
        return {};
    }
    const QJsonArray items = m_store.array(QLatin1String(kCollection));
    QVector<FeedbackEntry> result;
    result.reserve(items.size());
    for (const QJsonValue& value : items) {
        result.append(feedbackFromJson(value.toObject()));
    }
    std::sort(result.begin(), result.end(), [](const FeedbackEntry& a, const FeedbackEntry& b) {
        if (a.createdAt != b.createdAt) {
            return a.createdAt > b.createdAt;
        }
        return a.id > b.id;
    });
    return result;
}

QString FeedbackRepository::formatAsPlainText() const
{
    const QVector<FeedbackEntry> entries = fetchAll();
    if (entries.isEmpty()) {
        return QStringLiteral("No feedback entries recorded.");
    }

    QStringList blocks;
    blocks.reserve(entries.size());
    for (const auto& entry : entries) {
        const QString ts = QDateTime::fromMSecsSinceEpoch(entry.createdAt).toString(Qt::ISODate);
        blocks.append(QStringLiteral("[%1] %2 (Rating: %3/5)\n%4")
                          .arg(ts, entry.type)
                          .arg(entry.rating)
                          .arg(entry.message));
    }
    return blocks.join(QStringLiteral("\n\n---\n\n"));
}

} // namespace moodboost

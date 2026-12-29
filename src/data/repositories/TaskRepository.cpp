// SPDX-License-Identifier: GPL-3.0-or-later
#include "repositories/TaskRepository.h"

#include "JsonHelpers.h"
#include "core/VaultStore.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace moodboost {

namespace {

constexpr const char* kCollection = "tasks";

TaskItem taskFromJson(const QJsonObject& obj)
{
    TaskItem task;
    task.id = jsonutil::int64(obj, "id");
    task.title = jsonutil::string(obj, "title");
    task.notes = jsonutil::string(obj, "notes");
    task.dueDate = jsonutil::string(obj, "dueDate");
    task.priority = jsonutil::integer(obj, "priority", 1);
    task.tags = jsonutil::string(obj, "tags");
    task.isCompleted = jsonutil::boolean(obj, "isCompleted");
    task.sortOrder = jsonutil::integer(obj, "sortOrder");
    task.createdAt = jsonutil::int64(obj, "createdAt");
    task.updatedAt = jsonutil::int64(obj, "updatedAt");
    task.completedAt = jsonutil::optionalInt64(obj, "completedAt");
    return task;
}

QJsonObject taskToJson(const TaskItem& task)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("id"), task.id);
    obj.insert(QStringLiteral("title"), task.title);
    obj.insert(QStringLiteral("notes"), task.notes);
    obj.insert(QStringLiteral("dueDate"), task.dueDate);
    obj.insert(QStringLiteral("priority"), std::clamp(task.priority, 0, 2));
    obj.insert(QStringLiteral("tags"), task.tags);
    obj.insert(QStringLiteral("isCompleted"), task.isCompleted);
    obj.insert(QStringLiteral("sortOrder"), task.sortOrder);
    obj.insert(QStringLiteral("createdAt"), task.createdAt);
    obj.insert(QStringLiteral("updatedAt"), task.updatedAt);
    obj.insert(QStringLiteral("completedAt"), jsonutil::optionalInt64Value(task.completedAt));
    return obj;
}

} // namespace

TaskRepository::TaskRepository(VaultStore& store, QObject* parent)
    : QObject(parent)
    , m_store(store) {}

QString TaskRepository::normalizeTags(const QString& rawTags)
{
    static const QRegularExpression kSeparatorRe(QStringLiteral("[,\\s]+"));
    const QStringList tokens = rawTags.split(kSeparatorRe, Qt::SkipEmptyParts);

    QSet<QString> seen;
    QStringList normalized;
    normalized.reserve(tokens.size());

    for (const QString& raw : tokens) {
        QString tag = raw.trimmed().toLower();
        if (tag.isEmpty()) {
            continue;
        }
        if (!tag.startsWith(QLatin1Char('#'))) {
            tag.prepend(QLatin1Char('#'));
        }
        if (tag.size() <= 1) {
            continue;
        }
        if (!seen.contains(tag)) {
            seen.insert(tag);
            normalized.append(tag);
        }
    }
    return normalized.join(QLatin1Char(','));
}

qint64 TaskRepository::insert(TaskItem task)
{
    if (!m_store.isOpen()) {
        return 0;
    }

    const qint64 now = currentUtcMs();
    task.tags = normalizeTags(task.tags);
    task.priority = std::clamp(task.priority, 0, 2);
    if (task.createdAt == 0) {
        task.createdAt = now;
    }
    if (task.updatedAt == 0) {
        task.updatedAt = now;
    }
    if (task.isCompleted && !task.completedAt.has_value()) {
        task.completedAt = now;
    } else if (!task.isCompleted) {
        task.completedAt = std::nullopt;
    }

    QJsonArray items = m_store.array(QLatin1String(kCollection));
    int maxSortOrder = -1;
    for (const QJsonValue& value : items) {
        maxSortOrder = std::max(maxSortOrder, jsonutil::integer(value.toObject(), "sortOrder", -1));
    }
    task.sortOrder = maxSortOrder + 1;
    task.id = m_store.nextId(QLatin1String(kCollection));
    items.append(taskToJson(task));
    m_store.setArray(QLatin1String(kCollection), items);

    emit tasksChanged();
    return task.id;
}

bool TaskRepository::update(const TaskItem& task)
{
    if (!m_store.isOpen() || task.id <= 0) {
        return false;
    }

    const qint64 now = currentUtcMs();
    std::optional<qint64> completedAt = task.completedAt;
    if (task.isCompleted && !completedAt.has_value()) {
        completedAt = now;
    } else if (!task.isCompleted) {
        completedAt = std::nullopt;
    }

    QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (qsizetype i = 0; i < items.size(); ++i) {
        QJsonObject obj = items.at(i).toObject();
        if (jsonutil::int64(obj, "id") != task.id) {
            continue;
        }
        obj.insert(QStringLiteral("title"), task.title);
        obj.insert(QStringLiteral("notes"), task.notes);
        obj.insert(QStringLiteral("dueDate"), task.dueDate);
        obj.insert(QStringLiteral("priority"), std::clamp(task.priority, 0, 2));
        obj.insert(QStringLiteral("tags"), normalizeTags(task.tags));
        obj.insert(QStringLiteral("isCompleted"), task.isCompleted);
        obj.insert(QStringLiteral("updatedAt"), now);
        obj.insert(QStringLiteral("completedAt"), jsonutil::optionalInt64Value(completedAt));
        items.replace(i, obj);
        m_store.setArray(QLatin1String(kCollection), items);
        emit tasksChanged();
        return true;
    }
    return false;
}

bool TaskRepository::setCompleted(qint64 id, bool completed)
{
    if (!m_store.isOpen() || id <= 0) {
        return false;
    }

    const qint64 now = currentUtcMs();
    QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (qsizetype i = 0; i < items.size(); ++i) {
        QJsonObject obj = items.at(i).toObject();
        if (jsonutil::int64(obj, "id") != id) {
            continue;
        }
        obj.insert(QStringLiteral("isCompleted"), completed);
        obj.insert(QStringLiteral("updatedAt"), now);
        obj.insert(QStringLiteral("completedAt"), completed ? QJsonValue(static_cast<double>(now)) : QJsonValue(QJsonValue::Null));
        items.replace(i, obj);
        m_store.setArray(QLatin1String(kCollection), items);
        emit tasksChanged();
        return true;
    }
    return false;
}

bool TaskRepository::remove(qint64 id)
{
    if (!m_store.isOpen() || id <= 0) {
        return false;
    }
    QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (qsizetype i = 0; i < items.size(); ++i) {
        if (jsonutil::int64(items.at(i).toObject(), "id") == id) {
            items.removeAt(i);
            m_store.setArray(QLatin1String(kCollection), items);
            emit tasksChanged();
            return true;
        }
    }
    return false;
}

bool TaskRepository::updateSortOrders(const QVector<qint64>& orderedIds)
{
    if (!m_store.isOpen()) {
        return false;
    }

    const qint64 now = currentUtcMs();
    QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (qsizetype i = 0; i < orderedIds.size(); ++i) {
        const qint64 id = orderedIds.at(i);
        for (qsizetype j = 0; j < items.size(); ++j) {
            QJsonObject obj = items.at(j).toObject();
            if (jsonutil::int64(obj, "id") == id) {
                obj.insert(QStringLiteral("sortOrder"), i);
                obj.insert(QStringLiteral("updatedAt"), now);
                items.replace(j, obj);
                break;
            }
        }
    }
    m_store.setArray(QLatin1String(kCollection), items);
    emit tasksChanged();
    return true;
}

std::optional<TaskItem> TaskRepository::findById(qint64 id) const
{
    if (!m_store.isOpen() || id <= 0) {
        return std::nullopt;
    }
    const QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (const QJsonValue& value : items) {
        const QJsonObject obj = value.toObject();
        if (jsonutil::int64(obj, "id") == id) {
            return taskFromJson(obj);
        }
    }
    return std::nullopt;
}

QVector<TaskItem> TaskRepository::fetchAll() const
{
    if (!m_store.isOpen()) {
        return {};
    }
    const QJsonArray items = m_store.array(QLatin1String(kCollection));
    QVector<TaskItem> result;
    result.reserve(items.size());
    for (const QJsonValue& value : items) {
        result.append(taskFromJson(value.toObject()));
    }
    std::sort(result.begin(), result.end(), [](const TaskItem& a, const TaskItem& b) {
        if (a.sortOrder != b.sortOrder) {
            return a.sortOrder < b.sortOrder;
        }
        return a.id < b.id;
    });
    return result;
}

} // namespace moodboost

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/Types.h"

#include <QObject>
#include <QString>
#include <QVector>
#include <optional>

namespace moodboost {

class VaultStore;

class TaskRepository : public QObject {
    Q_OBJECT

public:
    explicit TaskRepository(VaultStore& store, QObject* parent = nullptr);

    /// Normalizes comma/space separated tags to lowercase `#tag1,#tag2` format.
    static QString normalizeTags(const QString& rawTags);

    qint64 insert(TaskItem task);
    bool update(const TaskItem& task);
    bool setCompleted(qint64 id, bool completed);
    bool remove(qint64 id);

    /// Persists new manual ordering (`sortOrder` = index in `orderedIds`).
    bool updateSortOrders(const QVector<qint64>& orderedIds);

    std::optional<TaskItem> findById(qint64 id) const;
    QVector<TaskItem> fetchAll() const;

signals:
    void tasksChanged();

private:
    VaultStore& m_store;
};

} // namespace moodboost

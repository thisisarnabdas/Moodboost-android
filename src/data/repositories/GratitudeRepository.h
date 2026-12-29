// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/Types.h"

#include <QObject>
#include <QString>
#include <QVector>
#include <optional>

namespace moodboost {

class VaultStore;

class GratitudeRepository : public QObject {
    Q_OBJECT

public:
    explicit GratitudeRepository(VaultStore& store, QObject* parent = nullptr);

    qint64 insert(GratitudeEntry entry);
    bool saveReflection(qint64 id, const QString& reflection);
    bool remove(qint64 id);

    std::optional<GratitudeEntry> findById(qint64 id) const;
    QVector<GratitudeEntry> fetchAll(int limit = 200) const;

signals:
    void gratitudeEntriesChanged();

private:
    VaultStore& m_store;
};

} // namespace moodboost

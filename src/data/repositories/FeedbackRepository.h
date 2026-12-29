// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/Types.h"

#include <QObject>
#include <QString>
#include <QVector>

namespace moodboost {

class VaultStore;

class FeedbackRepository : public QObject {
    Q_OBJECT

public:
    explicit FeedbackRepository(VaultStore& store, QObject* parent = nullptr);

    qint64 insert(FeedbackEntry entry);
    bool remove(qint64 id);
    QVector<FeedbackEntry> fetchAll() const;

    /// Formats feedback entries as human-readable plaintext for user-initiated export or mailto body.
    QString formatAsPlainText() const;

signals:
    void feedbackChanged();

private:
    VaultStore& m_store;
};

} // namespace moodboost

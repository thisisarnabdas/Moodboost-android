// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QMutex>
#include <QString>

#include <functional>

namespace moodboost {

/// In-memory JSON document backing the encrypted vault. Repositories read and
/// write named collections here; VaultService owns encryption and persistence.
class VaultStore {
public:
    static constexpr int kSchemaVersion = 1;

    VaultStore();
    VaultStore(const VaultStore&) = delete;
    VaultStore& operator=(const VaultStore&) = delete;

    void setChangeCallback(std::function<void()> callback);

    static QJsonObject createEmptyDocument(const QString& initialDisplayName = QString());
    static bool normalizeDocument(QJsonObject& document,
                                  bool* schemaMigrated = nullptr,
                                  QString* errorOut = nullptr);

    bool isOpen() const;
    void open(const QJsonObject& document);
    void close();

    QJsonObject document() const;

    QJsonArray array(const QString& collection) const;
    void setArray(const QString& collection, const QJsonArray& values);
    qint64 nextId(const QString& collection) const;

    QString setting(const QString& key, const QString& defaultValue = QString()) const;
    void setSetting(const QString& key, const QString& value);

    /// Groups multiple setArray/setSetting writes into one change notification
    /// (and therefore one encrypted save).
    void beginBatch();
    void endBatch();

private:
    void notifyChanged();

    mutable QMutex m_mutex;
    QJsonObject m_document;
    bool m_open = false;
    int m_batchDepth = 0;
    bool m_batchDirty = false;
    std::function<void()> m_onChanged;
};

} // namespace moodboost

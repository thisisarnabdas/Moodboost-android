// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/VaultStore.h"

#include <QJsonValue>
#include <QMutexLocker>

#include <algorithm>
#include <utility>

namespace moodboost {

namespace {

const char* const kCollections[] = {
    "moods",
    "tasks",
    "gratitude",
    "feedback",
    "cachedContent",
    "contentHistory",
    "gameStats",
    "achievements"
};

} // namespace

VaultStore::VaultStore() = default;

void VaultStore::setChangeCallback(std::function<void()> callback)
{
    QMutexLocker locker(&m_mutex);
    m_onChanged = std::move(callback);
}

QJsonObject VaultStore::createEmptyDocument(const QString& initialDisplayName)
{
    QJsonObject doc;
    doc.insert(QStringLiteral("schemaVersion"), kSchemaVersion);

    QJsonObject settings;
    if (!initialDisplayName.trimmed().isEmpty()) {
        settings.insert(QStringLiteral("display_name"), initialDisplayName.trimmed());
    }
    settings.insert(QStringLiteral("first_run_completed"), QStringLiteral("1"));
    doc.insert(QStringLiteral("settings"), settings);

    for (const char* name : kCollections) {
        doc.insert(QLatin1String(name), QJsonArray());
    }
    return doc;
}

bool VaultStore::normalizeDocument(QJsonObject& document,
                                   bool* schemaMigrated,
                                   QString* errorOut)
{
    if (schemaMigrated != nullptr) {
        *schemaMigrated = false;
    }
    if (document.isEmpty()) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Vault payload is empty.");
        }
        return false;
    }

    const QJsonValue versionValue = document.value(QStringLiteral("schemaVersion"));
    if (!versionValue.isDouble()) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Vault payload is missing its schema version.");
        }
        return false;
    }
    const double versionDouble = versionValue.toDouble(-1.0);
    if (versionDouble != static_cast<double>(static_cast<int>(versionDouble))
        || versionDouble < 1.0
        || versionDouble > static_cast<double>(kSchemaVersion)) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Vault payload schema version is not supported by this app version.");
        }
        return false;
    }
    int version = static_cast<int>(versionDouble);

    // Future schema upgrades are applied here in order. Version 1 is current.
    while (version < kSchemaVersion) {
        switch (version) {
        default:
            if (errorOut != nullptr) {
                *errorOut = QStringLiteral("No migration path exists for this vault schema version.");
            }
            return false;
        }
    }
    if (schemaMigrated != nullptr) {
        *schemaMigrated = false;
    }

    QJsonValue settingsValue = document.value(QStringLiteral("settings"));
    if (settingsValue.isUndefined() || settingsValue.isNull()) {
        document.insert(QStringLiteral("settings"), QJsonObject());
    } else if (!settingsValue.isObject()) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Vault settings block is not a JSON object.");
        }
        return false;
    }

    for (const char* name : kCollections) {
        const QString key = QLatin1String(name);
        const QJsonValue value = document.value(key);
        if (value.isUndefined() || value.isNull()) {
            document.insert(key, QJsonArray());
        } else if (!value.isArray()) {
            if (errorOut != nullptr) {
                *errorOut = QStringLiteral("Vault collection '%1' is not a JSON array.").arg(key);
            }
            return false;
        }
    }
    return true;
}

bool VaultStore::isOpen() const
{
    QMutexLocker locker(&m_mutex);
    return m_open;
}

void VaultStore::open(const QJsonObject& document)
{
    QMutexLocker locker(&m_mutex);
    m_document = document;
    m_open = true;
    m_batchDepth = 0;
    m_batchDirty = false;
}

void VaultStore::close()
{
    QMutexLocker locker(&m_mutex);
    m_document = QJsonObject();
    m_open = false;
    m_batchDepth = 0;
    m_batchDirty = false;
}

QJsonObject VaultStore::document() const
{
    QMutexLocker locker(&m_mutex);
    return m_open ? m_document : QJsonObject();
}

QJsonArray VaultStore::array(const QString& collection) const
{
    QMutexLocker locker(&m_mutex);
    if (!m_open) {
        return {};
    }
    return m_document.value(collection).toArray();
}

void VaultStore::setArray(const QString& collection, const QJsonArray& values)
{
    bool shouldNotify = false;
    {
        QMutexLocker locker(&m_mutex);
        if (!m_open) {
            return;
        }
        m_document.insert(collection, values);
        if (m_batchDepth > 0) {
            m_batchDirty = true;
        } else {
            shouldNotify = true;
        }
    }
    if (shouldNotify) {
        notifyChanged();
    }
}

qint64 VaultStore::nextId(const QString& collection) const
{
    const QJsonArray items = array(collection);
    qint64 maxId = 0;
    for (const QJsonValue& value : items) {
        const QJsonObject obj = value.toObject();
        maxId = std::max(maxId, obj.value(QStringLiteral("id")).toInteger(0));
    }
    return maxId + 1;
}

QString VaultStore::setting(const QString& key, const QString& defaultValue) const
{
    QMutexLocker locker(&m_mutex);
    if (!m_open) {
        return defaultValue;
    }
    const QJsonObject settings = m_document.value(QStringLiteral("settings")).toObject();
    const QJsonValue value = settings.value(key);
    if (value.isString()) {
        return value.toString();
    }
    if (value.isBool()) {
        return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    }
    if (value.isDouble()) {
        const double number = value.toDouble();
        if (static_cast<double>(static_cast<qint64>(number)) == number) {
            return QString::number(static_cast<qint64>(number));
        }
        return QString::number(number, 'g', 15);
    }
    return defaultValue;
}

void VaultStore::setSetting(const QString& key, const QString& value)
{
    bool shouldNotify = false;
    {
        QMutexLocker locker(&m_mutex);
        if (!m_open) {
            return;
        }
        QJsonObject settings = m_document.value(QStringLiteral("settings")).toObject();
        settings.insert(key, value);
        m_document.insert(QStringLiteral("settings"), settings);
        if (m_batchDepth > 0) {
            m_batchDirty = true;
        } else {
            shouldNotify = true;
        }
    }
    if (shouldNotify) {
        notifyChanged();
    }
}

void VaultStore::beginBatch()
{
    QMutexLocker locker(&m_mutex);
    ++m_batchDepth;
}

void VaultStore::endBatch()
{
    bool shouldNotify = false;
    {
        QMutexLocker locker(&m_mutex);
        if (m_batchDepth <= 0) {
            return;
        }
        --m_batchDepth;
        if (m_batchDepth == 0 && m_batchDirty) {
            m_batchDirty = false;
            shouldNotify = true;
        }
    }
    if (shouldNotify) {
        notifyChanged();
    }
}

void VaultStore::notifyChanged()
{
    std::function<void()> callback;
    {
        QMutexLocker locker(&m_mutex);
        callback = m_onChanged;
    }
    if (callback) {
        callback();
    }
}

} // namespace moodboost

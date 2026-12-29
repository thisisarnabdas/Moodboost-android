// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <optional>

namespace moodboost::jsonutil {

inline QString string(const QJsonObject& obj, const char* key, const QString& defaultValue = QString()) {
    const QJsonValue value = obj.value(QLatin1String(key));
    return value.isString() ? value.toString() : defaultValue;
}

inline qint64 int64(const QJsonObject& obj, const char* key, qint64 defaultValue = 0) {
    const QJsonValue value = obj.value(QLatin1String(key));
    return value.isDouble() ? value.toInteger(defaultValue) : defaultValue;
}

inline int integer(const QJsonObject& obj, const char* key, int defaultValue = 0) {
    const QJsonValue value = obj.value(QLatin1String(key));
    if (!value.isDouble()) {
        return defaultValue;
    }
    return static_cast<int>(value.toInteger(defaultValue));
}

inline bool boolean(const QJsonObject& obj, const char* key, bool defaultValue = false) {
    const QJsonValue value = obj.value(QLatin1String(key));
    return value.isBool() ? value.toBool() : defaultValue;
}

inline std::optional<qint64> optionalInt64(const QJsonObject& obj, const char* key) {
    const QJsonValue value = obj.value(QLatin1String(key));
    if (value.isDouble()) {
        return value.toInteger(0);
    }
    return std::nullopt;
}

inline std::optional<int> optionalInt(const QJsonObject& obj, const char* key) {
    const QJsonValue value = obj.value(QLatin1String(key));
    if (value.isDouble()) {
        return static_cast<int>(value.toInteger(0));
    }
    return std::nullopt;
}

inline QJsonValue optionalInt64Value(const std::optional<qint64>& value) {
    return value.has_value() ? QJsonValue(static_cast<double>(*value)) : QJsonValue(QJsonValue::Null);
}

inline QJsonValue optionalIntValue(const std::optional<int>& value) {
    return value.has_value() ? QJsonValue(*value) : QJsonValue(QJsonValue::Null);
}

} // namespace moodboost::jsonutil

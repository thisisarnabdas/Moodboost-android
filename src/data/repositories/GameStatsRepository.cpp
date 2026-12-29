// SPDX-License-Identifier: GPL-3.0-or-later
#include "repositories/GameStatsRepository.h"

#include "JsonHelpers.h"
#include "core/VaultStore.h"

#include <QJsonArray>
#include <QJsonObject>

#include <algorithm>

namespace moodboost {

namespace {

constexpr const char* kCollection = "gameStats";

GameStatRecord statFromJson(const QJsonObject& obj)
{
    GameStatRecord rec;
    rec.gameId = jsonutil::string(obj, "gameId");
    rec.variant = jsonutil::string(obj, "variant");
    rec.highScore = jsonutil::integer(obj, "highScore");
    rec.bestTimeMs = jsonutil::optionalInt64(obj, "bestTimeMs");
    rec.wins = jsonutil::integer(obj, "wins");
    rec.losses = jsonutil::integer(obj, "losses");
    rec.draws = jsonutil::integer(obj, "draws");
    rec.progressJson = jsonutil::string(obj, "progressJson");
    rec.updatedAt = jsonutil::int64(obj, "updatedAt");
    return rec;
}

QJsonObject statToJson(const GameStatRecord& rec, qint64 updatedAtMs)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("gameId"), rec.gameId);
    obj.insert(QStringLiteral("variant"), rec.variant);
    obj.insert(QStringLiteral("highScore"), rec.highScore);
    obj.insert(QStringLiteral("bestTimeMs"), jsonutil::optionalInt64Value(rec.bestTimeMs));
    obj.insert(QStringLiteral("wins"), rec.wins);
    obj.insert(QStringLiteral("losses"), rec.losses);
    obj.insert(QStringLiteral("draws"), rec.draws);
    obj.insert(QStringLiteral("progressJson"), rec.progressJson);
    obj.insert(QStringLiteral("updatedAt"), updatedAtMs);
    return obj;
}

bool matches(const QJsonObject& obj, const QString& gameId, const QString& variant)
{
    return jsonutil::string(obj, "gameId") == gameId
           && jsonutil::string(obj, "variant") == variant;
}

std::optional<GameStatRecord> findInArray(const QJsonArray& items, const QString& gameId, const QString& variant)
{
    for (const QJsonValue& value : items) {
        const QJsonObject obj = value.toObject();
        if (matches(obj, gameId, variant)) {
            return statFromJson(obj);
        }
    }
    return std::nullopt;
}

void writeUpsert(QJsonArray& items, const GameStatRecord& record, qint64 updatedAtMs)
{
    const QJsonObject encoded = statToJson(record, updatedAtMs);
    for (qsizetype i = 0; i < items.size(); ++i) {
        if (matches(items.at(i).toObject(), record.gameId, record.variant)) {
            items.replace(i, encoded);
            return;
        }
    }
    items.append(encoded);
}

} // namespace

GameStatsRepository::GameStatsRepository(VaultStore& store, QObject* parent)
    : QObject(parent)
    , m_store(store) {}

GameStatRecord GameStatsRepository::getOrDefault(const QString& gameId, const QString& variant) const {
    GameStatRecord rec;
    rec.gameId = gameId;
    rec.variant = variant;
    if (!m_store.isOpen() || gameId.isEmpty()) {
        return rec;
    }
    if (const auto stored = findInArray(m_store.array(QLatin1String(kCollection)), gameId, variant)) {
        return *stored;
    }
    return rec;
}

bool GameStatsRepository::upsert(const GameStatRecord& record) {
    if (!m_store.isOpen() || record.gameId.isEmpty()) {
        return false;
    }
    const qint64 now = record.updatedAt != 0 ? record.updatedAt : currentUtcMs();
    QJsonArray items = m_store.array(QLatin1String(kCollection));
    writeUpsert(items, record, now);
    m_store.setArray(QLatin1String(kCollection), items);
    emit gameStatsChanged();
    return true;
}

bool GameStatsRepository::recordScore(const QString& gameId, int score, const QString& variant) {
    if (!m_store.isOpen() || gameId.isEmpty()) {
        return false;
    }
    QJsonArray items = m_store.array(QLatin1String(kCollection));
    const auto stored = findInArray(items, gameId, variant);
    if (stored.has_value() && score <= stored->highScore) {
        return true;
    }
    GameStatRecord rec = stored.value_or(GameStatRecord{gameId, variant});
    rec.highScore = std::max(rec.highScore, score);
    writeUpsert(items, rec, currentUtcMs());
    m_store.setArray(QLatin1String(kCollection), items);
    emit gameStatsChanged();
    return true;
}

bool GameStatsRepository::recordCompletionTime(const QString& gameId, qint64 elapsedMs, const QString& variant) {
    if (!m_store.isOpen() || gameId.isEmpty() || elapsedMs < 0) {
        return false;
    }
    QJsonArray items = m_store.array(QLatin1String(kCollection));
    const auto stored = findInArray(items, gameId, variant);
    if (stored.has_value() && stored->bestTimeMs.has_value()
        && elapsedMs >= *stored->bestTimeMs) {
        return true;
    }
    GameStatRecord rec = stored.value_or(GameStatRecord{gameId, variant});
    if (!rec.bestTimeMs.has_value() || elapsedMs < *rec.bestTimeMs) {
        rec.bestTimeMs = elapsedMs;
    }
    writeUpsert(items, rec, currentUtcMs());
    m_store.setArray(QLatin1String(kCollection), items);
    emit gameStatsChanged();
    return true;
}

bool GameStatsRepository::recordMatchOutcome(const QString& gameId, int outcome, const QString& variant) {
    if (!m_store.isOpen() || gameId.isEmpty()) {
        return false;
    }
    QJsonArray items = m_store.array(QLatin1String(kCollection));
    GameStatRecord rec = findInArray(items, gameId, variant).value_or(GameStatRecord{gameId, variant});
    if (outcome > 0) {
        rec.wins += 1;
    } else if (outcome < 0) {
        rec.losses += 1;
    } else {
        rec.draws += 1;
    }
    writeUpsert(items, rec, currentUtcMs());
    m_store.setArray(QLatin1String(kCollection), items);
    emit gameStatsChanged();
    return true;
}

QVector<GameStatRecord> GameStatsRepository::fetchAll() const {
    if (!m_store.isOpen()) {
        return {};
    }
    const QJsonArray items = m_store.array(QLatin1String(kCollection));
    QVector<GameStatRecord> result;
    result.reserve(items.size());
    for (const QJsonValue& value : items) {
        result.append(statFromJson(value.toObject()));
    }
    std::sort(result.begin(), result.end(), [](const GameStatRecord& a, const GameStatRecord& b) {
        if (a.gameId != b.gameId) {
            return a.gameId < b.gameId;
        }
        return a.variant < b.variant;
    });
    return result;
}

} // namespace moodboost

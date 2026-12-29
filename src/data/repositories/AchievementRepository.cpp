// SPDX-License-Identifier: GPL-3.0-or-later
#include "repositories/AchievementRepository.h"

#include "JsonHelpers.h"
#include "core/VaultStore.h"

#include <QJsonArray>
#include <QJsonObject>

#include <algorithm>

namespace moodboost {

namespace {
constexpr const char* kCollection = "achievements";
}

AchievementRepository::AchievementRepository(VaultStore& store, QObject* parent)
    : QObject(parent)
    , m_store(store) {}

const QVector<AchievementDefinition>& AchievementRepository::allDefinitions() {
    static const QVector<AchievementDefinition> defs = {
        {QStringLiteral("streak_3"), QStringLiteral("3-Day Spark"), QStringLiteral("Log your mood for 3 consecutive days."), QStringLiteral("🔥")},
        {QStringLiteral("streak_7"), QStringLiteral("Week of Reflection"), QStringLiteral("Log your mood for 7 consecutive days."), QStringLiteral("🌟")},
        {QStringLiteral("streak_14"), QStringLiteral("Two-Week Habit"), QStringLiteral("Log your mood for 14 consecutive days."), QStringLiteral("💪")},
        {QStringLiteral("streak_30"), QStringLiteral("30-Day Dedication"), QStringLiteral("Log your mood for 30 consecutive days."), QStringLiteral("🏆")},
        {QStringLiteral("streak_60"), QStringLiteral("60-Day Steadfast"), QStringLiteral("Log your mood for 60 consecutive days."), QStringLiteral("💎")},
        {QStringLiteral("streak_100"), QStringLiteral("Century Club"), QStringLiteral("Log your mood for 100 consecutive days."), QStringLiteral("👑")},
        {QStringLiteral("streak_365"), QStringLiteral("Full Year of Mindfulness"), QStringLiteral("Log your mood for 365 consecutive days."), QStringLiteral("🌈")},
        {QStringLiteral("snake_100"), QStringLiteral("Snake Charmer"), QStringLiteral("Score 100 or more points in Snake."), QStringLiteral("🐍")},
        {QStringLiteral("snake_500"), QStringLiteral("Serpent Master"), QStringLiteral("Score 500 or more points in Snake."), QStringLiteral("🐉")},
        {QStringLiteral("ttt_hard_win"), QStringLiteral("Grand Tactician"), QStringLiteral("Win a game of Tic-Tac-Toe on Hard difficulty."), QStringLiteral("⭕")},
        {QStringLiteral("memory_fast"), QStringLiteral("Sharp Mind"), QStringLiteral("Complete Memory Match in record time."), QStringLiteral("🧠")},
        {QStringLiteral("2048_512"), QStringLiteral("Rising Powers"), QStringLiteral("Reach the 512 tile in 2048."), QStringLiteral("🔢")},
        {QStringLiteral("2048_2048"), QStringLiteral("2048 Champion"), QStringLiteral("Reach the 2048 tile in 2048."), QStringLiteral("🎯")},
        {QStringLiteral("minesweeper_win"), QStringLiteral("Mine Clearer"), QStringLiteral("Clear a Minesweeper board."), QStringLiteral("🚩")},
        {QStringLiteral("tetris_1000"), QStringLiteral("Block Architect"), QStringLiteral("Score 1,000 or more points in Tetris."), QStringLiteral("🧱")},
    };
    return defs;
}

AchievementDefinition AchievementRepository::definitionFor(const QString& id) {
    for (const auto& def : allDefinitions()) {
        if (def.id == id) {
            return def;
        }
    }
    return AchievementDefinition{id, id, QString(), QStringLiteral("??")};
}

bool AchievementRepository::unlock(const QString& achievementId, qint64 unlockedAtMs) {
    if (!m_store.isOpen() || achievementId.isEmpty()) {
        return false;
    }

    QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (const QJsonValue& value : items) {
        if (jsonutil::string(value.toObject(), "achievementId") == achievementId) {
            return false;
        }
    }
    QJsonObject obj;
    obj.insert(QStringLiteral("achievementId"), achievementId);
    obj.insert(QStringLiteral("unlockedAt"), unlockedAtMs);
    items.append(obj);
    m_store.setArray(QLatin1String(kCollection), items);
    emit achievementUnlocked(achievementId);
    return true;
}

bool AchievementRepository::isUnlocked(const QString& achievementId) const {
    if (!m_store.isOpen() || achievementId.isEmpty()) {
        return false;
    }
    const QJsonArray items = m_store.array(QLatin1String(kCollection));
    for (const QJsonValue& value : items) {
        if (jsonutil::string(value.toObject(), "achievementId") == achievementId) {
            return true;
        }
    }
    return false;
}

QVector<AchievementRecord> AchievementRepository::fetchUnlockedDesc() const {
    if (!m_store.isOpen()) {
        return {};
    }
    const QJsonArray items = m_store.array(QLatin1String(kCollection));
    QVector<AchievementRecord> result;
    result.reserve(items.size());
    for (const QJsonValue& value : items) {
        const QJsonObject obj = value.toObject();
        AchievementRecord rec;
        rec.achievementId = jsonutil::string(obj, "achievementId");
        rec.unlockedAt = jsonutil::int64(obj, "unlockedAt");
        result.append(rec);
    }
    std::sort(result.begin(), result.end(), [](const AchievementRecord& a, const AchievementRecord& b) {
        if (a.unlockedAt != b.unlockedAt) {
            return a.unlockedAt > b.unlockedAt;
        }
        return a.achievementId < b.achievementId;
    });
    return result;
}

} // namespace moodboost

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QString>
#include <QVariantList>

struct sqlite3;

// SQLCipher-backed data layer (C API, no QtSql). The database file is a
// standard SQLCipher 4.x file opened with the raw Argon2id key derived
// by Vault, byte-compatible with the desktop app's vault database.
// Schema is the desktop v1 schema (see Vault::applySchemaIfNeeded);
// this layer only queries the subset Android uses.
class Database {
public:
    Database();
    ~Database();

    // Opens the encrypted vault file with a raw 32-byte key.
    bool openVaultFile(const QString &path, const QByteArray &rawKey32, QString *errorOut = nullptr);
    void close();
    bool isOpen() const { return m_db != nullptr; }
    sqlite3 *handle() const { return m_db; }
    QString filePath() const { return m_filePath; }
    bool rekey(const QByteArray &newRawKey32, QString *errorOut = nullptr);

    static bool isEncryptedOnDisk(const QString &path);
    static QString sqlCipherVersion();
    static int readUserVersion(sqlite3 *db);
    // Creates the full desktop v1 schema when user_version < 1.
    static bool applySchemaIfNeeded(sqlite3 *db, QString *errorOut = nullptr);

    // Moods
    QVariantList fetchMoods() const;
    bool insertMood(const QString &moodKey, int valence, const QString &note,
                    qint64 createdAtMs, int tzOffsetMin);
    bool updateMood(qint64 id, const QString &moodKey, int valence, const QString &note);
    bool setMoodReflection(qint64 id, const QString &reflection);
    qint64 lastInsertRowid() const;
    bool deleteMood(qint64 id);

    // Tasks
    QVariantList fetchTasks() const;
    bool insertTask(const QString &title, int priority, const QString &dueDateIso,
                    qint64 createdAtMs, qint64 updatedAtMs);
    bool insertTaskFull(const QString &title, const QString &notes, const QString &dueDateIso,
                        int priority, const QString &tags, bool completed,
                        qint64 createdAtMs, qint64 updatedAtMs, qint64 completedAtMs);
    bool updateTask(qint64 id, const QString &title, const QString &notes, const QString &dueDateIso,
                    int priority, const QString &tags, bool completed, qint64 updatedAtMs);
    bool reorderTasks(const QVariantList &orderedIds);
    bool setTaskCompleted(qint64 id, bool completed, qint64 completedAtMs);
    bool deleteTask(qint64 id);

    // Gratitude
    QVariantList fetchGratitude() const;
    bool insertGratitude(const QString &prompt, const QString &response,
                         qint64 createdAtMs, int tzOffsetMin);
    bool setGratitudeReflection(qint64 id, const QString &reflection);

    // Companion chat
    QVariantList fetchChat(int limit = 100) const;
    bool insertChat(const QString &role, const QString &content, qint64 createdAtMs);
    bool clearChat();

    // Settings / key-value
    QString setting(const QString &key, const QString &fallback = {}) const;
    bool setSetting(const QString &key, const QString &value);
    bool removeSetting(const QString &key);

    // Game stats (desktop game_stats table: game_id + variant)
    QVariantMap gameStat(const QString &gameId, const QString &variant = {}) const;
    bool recordGameScore(const QString &gameId, int score, const QString &variant = {});
    bool recordGameTime(const QString &gameId, qint64 elapsedMs, const QString &variant = {});
    bool recordGameOutcome(const QString &gameId, int outcome, const QString &variant = {});

    // Achievements (desktop achievements table)
    QVariantList fetchAchievements() const;
    bool unlockAchievement(const QString &achievementId, qint64 unlockedAtMs);
    bool isAchievementUnlocked(const QString &achievementId) const;

    bool clearAllData();

    // Replaces mood/task/gratitude/chat rows from a plain SQLite file
    // (legacy pre-vault Android DB or a decrypted backup/snapshot).
    // PIN-era keys (pin_*, ui_dark) in the source are not imported.
    bool importPlainRowsFrom(const QString &plainPath, QString *errorOut = nullptr);

private:
    sqlite3 *m_db = nullptr;
    QString m_filePath;
};

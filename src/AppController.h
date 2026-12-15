// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "AiCompanion.h"
#include "Database.h"
#include "SafetyFilter.h"
#include "TorChat.h"
#include "Vault.h"

#include <QJniObject>
#include <QNetworkAccessManager>
#include <QTimer>
#include <QObject>
#include <QVariantList>

class QNetworkReply;

// Single QML-facing facade. QML binds to the properties below; every
// mutation reloads from SQLite (personal-data volumes are tiny, so this
// stays simple and fast, no background threads needed) and emits
// dataChanged() once.
class AppController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList moodEntries READ moodEntries NOTIFY dataChanged)
    Q_PROPERTY(QVariantList tasks READ tasks NOTIFY dataChanged)
    Q_PROPERTY(QVariantList gratitudeEntries READ gratitudeEntries NOTIFY dataChanged)
    Q_PROPERTY(QVariantList moodDefinitions READ moodDefinitions NOTIFY dataChanged)
    Q_PROPERTY(QVariantList trend7 READ trend7 NOTIFY dataChanged)
    Q_PROPERTY(QVariantList moodCounts READ moodCounts NOTIFY dataChanged)
    Q_PROPERTY(QVariantList achievements READ achievements NOTIFY dataChanged)
    Q_PROPERTY(int gameStatsRevision READ gameStatsRevision NOTIFY dataChanged)
    Q_PROPERTY(QVariantList helplines READ helplines NOTIFY dataChanged)
    Q_PROPERTY(QVariantList libraryItems READ libraryItems NOTIFY dataChanged)
    Q_PROPERTY(QVariantList chatMessages READ chatMessages NOTIFY dataChanged)
    Q_PROPERTY(int streakDays READ streakDays NOTIFY dataChanged)
    Q_PROPERTY(int longestStreak READ longestStreak NOTIFY dataChanged)
    Q_PROPERTY(int totalEntries READ totalEntries NOTIFY dataChanged)
    Q_PROPERTY(int daysSinceFirstEntry READ daysSinceFirstEntry NOTIFY dataChanged)
    Q_PROPERTY(double averageEntriesPerDay READ averageEntriesPerDay NOTIFY dataChanged)
    Q_PROPERTY(int openTasks READ openTasks NOTIFY dataChanged)
    Q_PROPERTY(QString todayMoodKey READ todayMoodKey NOTIFY dataChanged)
    Q_PROPERTY(QString dailyAffirmation READ dailyAffirmation NOTIFY dataChanged)
    Q_PROPERTY(QString gratitudePrompt READ gratitudePrompt NOTIFY dataChanged)
    Q_PROPERTY(bool vaultExists READ vaultExists NOTIFY dataChanged)
    Q_PROPERTY(bool vaultUnlocked READ vaultUnlocked NOTIFY dataChanged)
    Q_PROPERTY(QString displayName READ displayName NOTIFY dataChanged)
    Q_PROPERTY(bool vaultBusy READ vaultBusy NOTIFY dataChanged)
    Q_PROPERTY(QString vaultStatusText READ vaultStatusText NOTIFY dataChanged)
    Q_PROPERTY(int vaultBackoffSeconds READ vaultBackoffSeconds NOTIFY dataChanged)
    Q_PROPERTY(QStringList recentVaults READ recentVaults NOTIFY dataChanged)
    Q_PROPERTY(bool legacyPending READ legacyPending NOTIFY dataChanged)
    Q_PROPERTY(bool darkMode READ darkMode NOTIFY dataChanged)
    Q_PROPERTY(bool libraryBusy READ libraryBusy NOTIFY dataChanged)
    Q_PROPERTY(QString libraryError READ libraryError NOTIFY dataChanged)
    Q_PROPERTY(qint64 lastMoodEntryId READ lastMoodEntryId NOTIFY dataChanged)
    Q_PROPERTY(QString moodReflectionPreview READ moodReflectionPreview NOTIFY dataChanged)
    Q_PROPERTY(bool moodReflectionCrisis READ moodReflectionCrisis NOTIFY dataChanged)
    Q_PROPERTY(bool moodReflectionBusy READ moodReflectionBusy NOTIFY dataChanged)
    Q_PROPERTY(QString debugInfoText READ debugInfoText NOTIFY dataChanged)
    Q_PROPERTY(bool backupPickerActive READ backupPickerActive NOTIFY dataChanged)
    Q_PROPERTY(bool crisisAlert READ crisisAlert NOTIFY dataChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY dataChanged)
    Q_PROPERTY(QObject *torChat READ torChat CONSTANT)
    Q_PROPERTY(QObject *aiCompanion READ aiCompanion CONSTANT)

public:
    explicit AppController(QObject *parent = nullptr);

    QVariantList moodEntries() const { return m_moodEntries; }
    QVariantList tasks() const { return m_tasks; }
    QVariantList gratitudeEntries() const { return m_gratitudeEntries; }
    QVariantList moodDefinitions() const { return m_moodDefinitions; }
    QVariantList trend7() const { return m_trend7; }
    QVariantList moodCounts() const { return m_moodCounts; }
    QVariantList achievements() const { return m_achievements; }
    int gameStatsRevision() const { return m_gameStatsRevision; }
    QVariantList helplines() const { return m_helplines; }
    QVariantList libraryItems() const { return m_libraryItems; }
    QVariantList chatMessages() const { return m_chatMessages; }
    int streakDays() const { return m_streakDays; }
    int longestStreak() const { return m_longestStreak; }
    int totalEntries() const { return m_totalEntries; }
    int daysSinceFirstEntry() const { return m_daysSinceFirstEntry; }
    double averageEntriesPerDay() const { return m_averageEntriesPerDay; }
    int openTasks() const { return m_openTasks; }
    QString todayMoodKey() const { return m_todayMoodKey; }
    QString dailyAffirmation() const { return m_dailyAffirmation; }
    QString gratitudePrompt() const { return m_gratitudePrompt; }
    bool vaultExists() const { return m_vault.vaultExists(); }
    bool vaultUnlocked() const { return m_vaultUnlocked; }
    QString displayName() const { return m_displayName; }
    bool vaultBusy() const { return m_vaultBusy; }
    QString vaultStatusText() const { return m_vaultStatusText; }
    int vaultBackoffSeconds() const { return m_vaultBackoffSeconds; }
    QStringList recentVaults() const { return m_vault.recentVaultPaths(); }
    bool legacyPending() const { return m_legacyPending; }
    bool darkMode() const { return m_darkMode; }
    bool libraryBusy() const { return m_libraryBusy; }
    QString libraryError() const { return m_libraryError; }
    qint64 lastMoodEntryId() const { return m_lastMoodEntryId; }
    QString moodReflectionPreview() const { return m_moodReflectionPreview; }
    bool moodReflectionCrisis() const { return m_moodReflectionCrisis; }
    bool moodReflectionBusy() const { return m_moodReflectionBusy; }
    QString debugInfoText() const;
    bool backupPickerActive() const { return m_backupPickerActive; }
    bool crisisAlert() const { return m_crisisAlert; }
    QString errorText() const { return m_errorText; }
    QObject *torChat() const { return m_torChat; }
    QObject *aiCompanion() const { return m_ai; }

    // Moods
    Q_INVOKABLE bool addMood(const QString &moodKey, const QString &note);
    Q_INVOKABLE bool updateMood(qint64 id, const QString &moodKey, const QString &note);
    Q_INVOKABLE bool deleteMood(qint64 id);
    // Opt-in AI reflection on the last logged mood entry (desktop
    // MoodJournalWidget parity): result is previewed first, then saved
    // explicitly via saveMoodReflection().
    Q_INVOKABLE bool reflectMood(qint64 entryId, const QString &text);
    Q_INVOKABLE bool saveMoodReflection(qint64 entryId, const QString &text);
    Q_INVOKABLE void dismissMoodReflection();

    // Tasks
    Q_INVOKABLE bool addTask(const QString &title, int priority, const QString &dueDateIso);
    Q_INVOKABLE bool addTaskFull(const QString &title, const QString &notes, const QString &dueDateIso,
                                 int priority, const QString &tags, bool completed);
    Q_INVOKABLE bool updateTask(qint64 id, const QString &title, const QString &notes,
                                const QString &dueDateIso, int priority, const QString &tags,
                                bool completed);
    Q_INVOKABLE bool reorderTasks(const QVariantList &orderedIds);
    Q_INVOKABLE bool toggleTask(qint64 id, bool completed);
    Q_INVOKABLE bool deleteTask(qint64 id);

    // Gratitude / affirmations
    Q_INVOKABLE bool addGratitude(const QString &response);
    // AI reflection on a gratitude entry (desktop GratitudeJournalWidget
    // parity): same safety pipeline as chat, result saved on the entry.
    Q_INVOKABLE bool reflectGratitude(qint64 entryId, const QString &text);
    Q_INVOKABLE QString newGratitudePrompt();
    Q_INVOKABLE void refreshAffirmation();

    // Local companion (rule-based, on-device; see README for limits)
    Q_INVOKABLE QString sendCompanion(const QString &text);
    Q_INVOKABLE void clearChat();
    Q_INVOKABLE void dismissCrisisAlert();

    // Library (Internet Archive, online-only feature)
    Q_INVOKABLE void searchLibrary(const QString &query, const QString &moodKey);
    Q_INVOKABLE void openUrl(const QString &url);

    // Vault (desktop parity: SQLCipher + Argon2id, vault.meta)
    Q_INVOKABLE bool createVault(const QString &displayName, const QString &passphrase);
    Q_INVOKABLE bool unlockVault(const QString &passphrase);
    Q_INVOKABLE void lockNow();
    Q_INVOKABLE void setDisplayName(const QString &name);
    Q_INVOKABLE bool changePassphrase(const QString &currentPassphrase, const QString &newPassphrase);
    Q_INVOKABLE bool exportVaultBackup(const QString &backupPassphrase);
    Q_INVOKABLE bool importVaultBackup(const QString &backupPassphrase);
    Q_INVOKABLE bool openExistingFromDownloads();
    Q_INVOKABLE QVariantMap passphraseStrength(const QString &passphrase);
    Q_INVOKABLE int vaultBackoffRemaining();
    Q_INVOKABLE void setDarkMode(bool dark);
    Q_INVOKABLE void wipeAll();

    // Misc
    Q_INVOKABLE QString exportJson();
    Q_INVOKABLE bool copyText(const QString &text);
    Q_INVOKABLE int bestScore(const QString &game);
    Q_INVOKABLE void submitScore(const QString &game, int score);
    Q_INVOKABLE int bestScoreFor(const QString &game, const QString &variant);
    Q_INVOKABLE void submitScoreFor(const QString &game, int score, const QString &variant);
    Q_INVOKABLE qint64 bestTimeMs(const QString &game, const QString &variant);
    Q_INVOKABLE void submitTime(const QString &game, qint64 elapsedMs, const QString &variant);
    Q_INVOKABLE QVariantMap matchRecord(const QString &game, const QString &variant);
    Q_INVOKABLE void recordOutcome(const QString &game, int outcome, const QString &variant);
    Q_INVOKABLE bool unlockAchievement(const QString &achievementId);
    Q_INVOKABLE bool isAchievementUnlocked(const QString &achievementId);


signals:
    void dataChanged();

private:
    struct MoodDef {
        QString key;
        QString label;
        QString emoji;
        int valence;
        QString group; // affirmation group (ported from desktop Types.h)
        bool primary;  // shown in the journal logger's first grid (desktop Types.h)
    };

    struct AchievementDef {
        QString id;
        QString title;
        QString description;
        QString emoji;
    };
    static const QVector<AchievementDef> &achievementDefinitions();
    static const AchievementDef *achievementDefinitionFor(const QString &id);
    bool unlockAchievementInternal(const QString &achievementId);
    void refreshAchievements();

    static const QVector<MoodDef> &moodDefs();
    static QString groupForMood(const QString &moodKey);
    static int valenceForMood(const QString &moodKey);
    static int tzOffsetMinutesNow();
    static QString normalize(const QString &input);
    // Desktop TaskRepository::normalizeTags, verbatim.
    static QString normalizeTaskTags(const QString &rawTags);

    bool ensureDb();
    bool launchBackupPicker(const QString &passphrase);
    void onBackupPicked(int resultCode, const QJniObject &data);
    void startVaultImport(const QString &src, const QString &backupPassphrase);
    void reload();
    void computeStats();
    void loadBundledContent();
    void loadHelplines();
    QString deterministicAffirmation() const;
    QString deterministicAffirmationForMood(const QString &moodKey) const;
    void onLibraryFinished(QNetworkReply *reply);

    TorChat *m_torChat = nullptr;
    AiCompanion *m_ai = nullptr;

    Vault m_vault;
    bool m_vaultUnlocked = false;
    bool m_vaultBusy = false;
    QString m_displayName;
    QString m_vaultStatusText;
    int m_vaultBackoffSeconds = 0;
    QTimer m_backoffTimer;
    bool m_legacyPending = false;
    QString m_legacyPlainPath;
    void onVaultOpen();
    void setVaultStatus(const QString &text);

    QString m_pendingAiUserText;
    QString m_pendingImportPassphrase; // held while the SAF picker is open
    bool m_backupPickerActive = false; // suppresses auto-lock while picking
    qint64 m_pendingReflectionId = 0; // gratitude reflection in flight

    // Journal logger state (desktop MoodJournalWidget parity):
    // m_lastMoodEntryId is the entry the Reflect button acts on; a mood
    // reflection is previewed (never auto-saved) until the user saves it.
    qint64 m_lastMoodEntryId = 0;
    qint64 m_pendingMoodReflectionId = 0;
    QString m_moodReflectionPreview;
    bool m_moodReflectionCrisis = false;
    bool m_moodReflectionBusy = false;

    void onAiFinished(const QString &text);
    void onAiFailed(const QString &error);

    Database m_db;
    bool m_dbOk = false;
    QString m_errorText;

    QVariantList m_moodEntries;
    QVariantList m_tasks;
    QVariantList m_gratitudeEntries;
    QVariantList m_moodDefinitions;
    QVariantList m_trend7;
    QVariantList m_moodCounts;
    QVariantList m_achievements;
    int m_gameStatsRevision = 0;
    QVariantList m_helplines;
    QVariantList m_libraryItems;
    QVariantList m_chatMessages;

    int m_streakDays = 0;
    int m_longestStreak = 0;
    int m_totalEntries = 0;
    int m_daysSinceFirstEntry = 0;
    double m_averageEntriesPerDay = 0.0;
    int m_openTasks = 0;
    QString m_todayMoodKey;
    QString m_dailyAffirmation;
    QString m_gratitudePrompt;
    bool m_darkMode = false;
    bool m_libraryBusy = false;
    QString m_libraryError;
    bool m_crisisAlert = false;

    QMap<QString, QStringList> m_affirmationsByGroup;
    QMap<QString, QStringList> m_affirmationsBnByGroup;
    QStringList m_allAffirmations;
    QStringList m_allAffirmationsBn;
    QStringList m_gratitudePrompts;
    int m_refreshCounter = 0;

    // Deterministic safety layer (ported from desktop SafetyFilter +
    // CrisisClassifier): crisis/injection/advice/language-gate pipeline
    // runs in sendCompanion() before any model use. See
    // docs/ai-safety-architecture.md in the desktop tree.
    moodboost::SafetyFilter m_safety;

    QNetworkAccessManager *m_net = nullptr;
    QNetworkReply *m_libraryReply = nullptr;
};

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "AiCompanion.h"
#include "SafetyFilter.h"
#include "TorChat.h"
#include "data/repositories/AchievementRepository.h"
#include "data/repositories/ContentRepository.h"
#include "data/repositories/FeedbackRepository.h"
#include "data/repositories/GameStatsRepository.h"
#include "data/repositories/GratitudeRepository.h"
#include "data/repositories/MoodRepository.h"
#include "data/repositories/SettingsRepository.h"
#include "data/repositories/TaskRepository.h"
#include "vault/core/VaultService.h"

#include <QDate>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif
#include <QTranslator>
#include <QNetworkAccessManager>
#include <QTime>
#include <QTimer>
#include <QObject>
#include <QVariantList>

class QNetworkReply;

// Single QML-facing facade. QML binds to the properties below; every
// mutation reloads from the in-memory JWE vault document via the
// desktop repositories (personal-data volumes are tiny, so this stays
// simple and fast) and emits dataChanged() once. Companion chat is
// session-only memory, never persisted (desktop parity).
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
    // Old QML AuthPage binds legacyPending; JWE design has no legacy
    // migration, so it is permanently false (backend-only shim).
    Q_PROPERTY(bool legacyPending READ legacyPending CONSTANT)
    Q_PROPERTY(bool vaultUnlocked READ vaultUnlocked NOTIFY dataChanged)
    Q_PROPERTY(QString displayName READ displayName NOTIFY dataChanged)
    Q_PROPERTY(bool vaultBusy READ vaultBusy NOTIFY dataChanged)
    Q_PROPERTY(QString vaultStatusText READ vaultStatusText NOTIFY dataChanged)
    Q_PROPERTY(int vaultBackoffSeconds READ vaultBackoffSeconds NOTIFY dataChanged)
    Q_PROPERTY(QStringList recentVaults READ recentVaults NOTIFY dataChanged)
    Q_PROPERTY(bool darkMode READ darkMode NOTIFY dataChanged)
    Q_PROPERTY(bool libraryBusy READ libraryBusy NOTIFY dataChanged)
    Q_PROPERTY(QString libraryError READ libraryError NOTIFY dataChanged)
    Q_PROPERTY(qint64 lastMoodEntryId READ lastMoodEntryId NOTIFY dataChanged)
    Q_PROPERTY(QString moodReflectionPreview READ moodReflectionPreview NOTIFY dataChanged)
    Q_PROPERTY(bool moodReflectionCrisis READ moodReflectionCrisis NOTIFY dataChanged)
    Q_PROPERTY(bool moodReflectionBusy READ moodReflectionBusy NOTIFY dataChanged)
    Q_PROPERTY(QString debugInfoText READ debugInfoText NOTIFY dataChanged)
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    Q_PROPERTY(bool backupPickerActive READ backupPickerActive NOTIFY dataChanged)
    Q_PROPERTY(bool crisisAlert READ crisisAlert NOTIFY dataChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY dataChanged)
    Q_PROPERTY(QObject *torChat READ torChat CONSTANT)
    Q_PROPERTY(QObject *aiCompanion READ aiCompanion CONSTANT)
    // ---- Desktop-parity additions (slice D). All notify via the
    // existing dataChanged() so current QML bindings are untouched;
    // new surfaces may bind these when added. ----
    Q_PROPERTY(QVariantList libraryFavorites READ libraryFavorites NOTIFY dataChanged)
    Q_PROPERTY(QVariantList libraryHistory READ libraryHistory NOTIFY dataChanged)
    Q_PROPERTY(QVariantList libraryCache READ libraryCache NOTIFY dataChanged)
    Q_PROPERTY(QVariantList feedbackEntries READ feedbackEntries NOTIFY dataChanged)
    Q_PROPERTY(bool reminderEnabled READ reminderEnabled NOTIFY dataChanged)
    Q_PROPERTY(QString reminderTime READ reminderTime NOTIFY dataChanged)
    Q_PROPERTY(bool notificationsEnabled READ notificationsEnabled NOTIFY dataChanged)
    // Android runtime notification permission (slice D):
    // "granted"|"denied"|"notDetermined"|"unsupported" (host builds).
    Q_PROPERTY(QString notificationPermissionState READ notificationPermissionState NOTIFY dataChanged)
    Q_PROPERTY(bool reminderDue READ reminderDue NOTIFY dataChanged)
    Q_PROPERTY(QString reminderMessage READ reminderMessage NOTIFY dataChanged)
    Q_PROPERTY(QString themeMode READ themeMode NOTIFY dataChanged)
    Q_PROPERTY(QString languageCode READ languageCode NOTIFY dataChanged)
    Q_PROPERTY(int textScale READ textScale NOTIFY dataChanged)
    Q_PROPERTY(double fontScale READ fontScale NOTIFY dataChanged)
    Q_PROPERTY(bool reduceMotion READ reduceMotion NOTIFY dataChanged)
    Q_PROPERTY(int autoLockMinutes READ autoLockMinutes NOTIFY dataChanged)
    Q_PROPERTY(QString helplineCountry READ helplineCountry NOTIFY dataChanged)
    Q_PROPERTY(bool aiEnabled READ aiEnabled NOTIFY dataChanged)
    Q_PROPERTY(bool onlineContentEnabled READ onlineContentEnabled NOTIFY dataChanged)
    Q_PROPERTY(bool torChatEnabled READ torChatEnabled NOTIFY dataChanged)
    Q_PROPERTY(bool firstRunCompleted READ firstRunCompleted NOTIFY dataChanged)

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
    bool vaultExists() const { return m_vaultService.vaultExists(); }
    bool legacyPending() const { return false; }
    bool vaultUnlocked() const { return m_vaultUnlocked; }
    QString displayName() const { return m_displayName; }
    bool vaultBusy() const { return m_vaultBusy; }
    QString vaultStatusText() const { return m_vaultStatusText; }
    int vaultBackoffSeconds() const { return m_vaultBackoffSeconds; }
    QStringList recentVaults() const { return m_vaultService.recentVaultPaths(); }
    bool darkMode() const { return m_darkMode; }
    bool libraryBusy() const { return m_libraryBusy; }
    QString libraryError() const { return m_libraryError; }
    qint64 lastMoodEntryId() const { return m_lastMoodEntryId; }
    QString moodReflectionPreview() const { return m_moodReflectionPreview; }
    bool moodReflectionCrisis() const { return m_moodReflectionCrisis; }
    bool moodReflectionBusy() const { return m_moodReflectionBusy; }
    QString debugInfoText() const;
    QString appVersion() const;
    bool backupPickerActive() const { return m_backupPickerActive; }
    bool crisisAlert() const { return m_crisisAlert; }
    QString errorText() const { return m_errorText; }
    // Lazy: TorChat/AiCompanion (and AiCompanion's worker thread) are
    // created on first access, not in the constructor. The returned
    // object is stable thereafter, so CONSTANT remains accurate.
    QObject *torChat() const;
    QObject *aiCompanion() const;
    QVariantList libraryFavorites() const { return m_libraryFavorites; }
    QVariantList libraryHistory() const { return m_libraryHistory; }
    QVariantList libraryCache() const { return m_libraryCache; }
    QVariantList feedbackEntries() const { return m_feedbackEntries; }
    bool reminderEnabled() const { return m_reminderEnabled; }
    QString reminderTime() const { return m_reminderTime; }
    bool notificationsEnabled() const { return m_notificationsEnabled; }
    QString notificationPermissionState() const { return m_notificationPermissionState; }
    bool reminderDue() const { return m_reminderDue; }
    QString reminderMessage() const { return m_reminderMessage; }
    QString themeMode() const { return m_themeMode; }
    QString languageCode() const { return m_languageCode; }
    int textScale() const { return m_textScale; }
    double fontScale() const { return m_textScale / 100.0; }
    bool reduceMotion() const { return m_reduceMotion; }
    int autoLockMinutes() const { return m_autoLockMinutes; }
    QString helplineCountry() const { return m_helplineCountry; }
    bool aiEnabled() const { return m_aiEnabled; }
    bool onlineContentEnabled() const { return m_onlineContentEnabled; }
    bool torChatEnabled() const { return m_torChatEnabled; }
    bool firstRunCompleted() const { return m_firstRunCompleted; }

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

    // Library (Internet Archive; results cached offline-first in the
    // desktop cachedContent/contentHistory vault collections)
    Q_INVOKABLE void searchLibrary(const QString &query, const QString &moodKey);
    Q_INVOKABLE void openUrl(const QString &url);
    Q_INVOKABLE bool toggleLibraryFavorite(const QString &identifier);
    Q_INVOKABLE bool setLibraryFavorite(const QString &identifier, bool favorite);
    Q_INVOKABLE bool isLibraryFavorite(const QString &identifier);
    Q_INVOKABLE bool recordLibraryView(const QString &identifier);
    Q_INVOKABLE void clearLibraryHistory();
    // Purge expired cache, reload favorites/history/cache, and (when
    // libraryItems is empty) surface the offline cache as results.
    Q_INVOKABLE void refreshLibraryCache();
    Q_INVOKABLE void loadLibraryOffline();

    // Feedback (desktop feedback collection)
    Q_INVOKABLE bool submitFeedback(const QString &type, int rating, const QString &message);
    Q_INVOKABLE bool deleteFeedback(qint64 id);
    Q_INVOKABLE QString feedbackPlainText();
    // Writes feedbackPlainText() to Downloads/moodboost-feedback.txt
    // (MediaStore, text/plain). Plaintext by design: the QML caller
    // warning-gates it, exactly like the desktop feedback export
    // (no passphrase). False on failure / locked vault / host build.
    Q_INVOKABLE bool exportFeedbackPlainText();

    // Reminders (desktop ReminderService logic + Android inexact
    // AlarmManager background notification; see AppController.cpp).
    Q_INVOKABLE void setReminderEnabled(bool enabled);
    Q_INVOKABLE void setReminderTime(const QString &hhmm);
    Q_INVOKABLE void setNotificationsEnabled(bool enabled);
    // Android 13+ POST_NOTIFICATIONS runtime request; no-op when
    // already granted, below API 33, or on host builds. Result is
    // picked up via applicationStateChanged + a short poll timer and
    // surfaced through notificationPermissionState/dataChanged.
    Q_INVOKABLE void requestNotificationPermission();
    Q_INVOKABLE void checkReminderNow();
    Q_INVOKABLE void dismissReminder();

    // Settings parity (desktop settings keys / JWE protected-header UI prefs)
    Q_INVOKABLE void setThemeMode(const QString &mode); // system|light|dark
    Q_INVOKABLE void cycleThemeMode();
    Q_INVOKABLE void setLanguageCode(const QString &code); // en|bn|es|...
    Q_INVOKABLE void setTextScale(int percent); // clamped 85..150
    Q_INVOKABLE void setReduceMotion(bool reduce);
    Q_INVOKABLE void setAutoLockMinutes(int minutes); // clamped 1..60
    Q_INVOKABLE void setHelplineCountry(const QString &countryCode);
    Q_INVOKABLE QVariantList helplinesForCountry(const QString &countryCode);
    Q_INVOKABLE void setAiEnabled(bool enabled);
    Q_INVOKABLE void setOnlineContentEnabled(bool enabled);
    Q_INVOKABLE void setTorChatEnabled(bool enabled);
    Q_INVOKABLE void setFirstRunCompleted(bool completed);
    Q_INVOKABLE QString draft(const QString &key);
    Q_INVOKABLE void setDraft(const QString &key, const QString &text);
    Q_INVOKABLE void clearDraft(const QString &key);
    // Generic shared-settings access (Tor relay keys, drafts, sender
    // lists, ...). Values are stored verbatim in the vault settings.
    Q_INVOKABLE QString settingValue(const QString &key, const QString &fallback = QString());
    Q_INVOKABLE void setSettingValue(const QString &key, const QString &value);
    Q_INVOKABLE QString torSocksHost();
    Q_INVOKABLE void setTorSocksHost(const QString &host);
    Q_INVOKABLE int torSocksPort();
    Q_INVOKABLE void setTorSocksPort(int port);
    Q_INVOKABLE QString torOnionHost();
    Q_INVOKABLE void setTorOnionHost(const QString &host);
    Q_INVOKABLE int torOnionPort();
    Q_INVOKABLE void setTorOnionPort(int port);
    Q_INVOKABLE bool torOnionUseTls();
    Q_INVOKABLE void setTorOnionUseTls(bool useTls);

    // Vault (desktop parity: single-file JWE moodboost.jwe,
    // PBES2-HS512+A256KW + A256GCM; backup = .jwe copy)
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
    // Daily reminder fired (generic text only, desktop privacy rule).
    void reminderFired(const QString &message);

private:
    struct MoodDef {
        QString key;
        QString label;
        QString emoji;
        int valence;
        QString group; // affirmation group (ported from desktop Types.h)
        bool primary;  // shown in the journal logger's first grid (desktop Types.h)
    };

    bool unlockAchievementInternal(const QString &achievementId);
    void refreshAchievements();

    static const QVector<MoodDef> &moodDefs();
    static QString groupForMood(const QString &moodKey);
    static int valenceForMood(const QString &moodKey);
    static int tzOffsetMinutesNow();
    static QString normalize(const QString &input);
    // Desktop TaskRepository::normalizeTags, verbatim.
    static QString normalizeTaskTags(const QString &rawTags);

    bool ensureUnlocked();
    TorChat *ensureTorChat() const;
    AiCompanion *ensureAi() const;
    void applyUiPrefs();       // theme/language/text-scale from JWE protected header
    void applyLanguage(const QString &code);
    void applyTextScale();
    bool systemDark() const;
    void refreshParityState(); // settings/library/feedback/reminders from vault
    void checkReminder(const QDate &today, const QTime &now);
    // Recompute notificationPermissionState from the OS; emits
    // dataChanged() and re-syncs the alarm when it changed.
    void refreshNotificationPermissionState();
    // Arm/cancel the daily background alarm from the current
    // (unlocked-vault) settings + permission. No-op while locked:
    // settings are unknown then and an already-armed alarm must
    // survive lock/background/kill untouched.
    void syncReminderAlarm();
    // Unconditional alarm + shade-notification cancel (wipeAll).
    void cancelReminderAlarmAndNotification();
    void postReminderNotification(const QString &message);
    void settleNotificationPermissionRequest();
    void armIdleLock();
    bool aiExplicitlyDisabled() const;
    bool appendChat(const QString &role, const QString &content, qint64 atMs);
    void appendChatInMemory(const QString &role, const QString &content, qint64 atMs);
protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
private:
    bool launchBackupPicker(const QString &passphrase);
#ifdef Q_OS_ANDROID
    void onBackupPicked(int resultCode, const QJniObject &data);
#endif
    void startVaultImport(const QString &src, const QString &backupPassphrase);
    void reload();
    void computeStats();
    void loadBundledContent();
    void loadHelplines();
    QString deterministicAffirmation() const;
    QString deterministicAffirmationForMood(const QString &moodKey) const;
    void onLibraryFinished(QNetworkReply *reply);

    mutable TorChat *m_torChat = nullptr;
    mutable AiCompanion *m_ai = nullptr;

    // Desktop JWE vault + repositories over its in-memory store.
    // Declaration order matters: repositories bind to the service's
    // store, so the service is constructed first / destroyed last.
    moodboost::VaultService m_vaultService;
    moodboost::MoodRepository m_moodRepo;
    moodboost::TaskRepository m_taskRepo;
    moodboost::GratitudeRepository m_gratitudeRepo;
    moodboost::GameStatsRepository m_gameStatsRepo;
    moodboost::AchievementRepository m_achievementRepo;
    moodboost::ContentRepository m_contentRepo;
    moodboost::FeedbackRepository m_feedbackRepo;
    moodboost::SettingsRepository m_settingsRepo;
    bool m_vaultUnlocked = false;
    bool m_vaultBusy = false;
    QString m_displayName;
    QString m_vaultStatusText;
    int m_vaultBackoffSeconds = 0;
    QTimer m_backoffTimer;
    // freshCreate: push the pre-setup session UI prefs into the new
    // vault header; unlock/import take the header prefs as-is.
    void onVaultOpen(bool freshCreate = false);
    QVariantList fetchLibraryCacheList(bool favoritesOnly) const;
    QVariantList fetchLibraryHistoryList() const;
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

    bool m_storeOk = false;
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
    QVariantList m_libraryFavorites;
    QVariantList m_libraryHistory;
    QVariantList m_libraryCache;
    QVariantList m_feedbackEntries;

    // Desktop-parity settings state (defaults = desktop
    // SettingsRepository defaults; absent ai_enabled means disabled).
    QString m_themeMode = QStringLiteral("system");
    bool m_darkOverrideSet = false; // session-only setDarkMode under "system"
    bool m_darkOverride = false;
    QString m_languageCode = QStringLiteral("en");
    int m_textScale = 100;
    double m_baseFontPointSize = 0.0;
    QTranslator m_translator;
    bool m_translatorInstalled = false;
    bool m_reduceMotion = false;
    int m_autoLockMinutes = 5;
    QString m_helplineCountry = QStringLiteral("US");
    bool m_aiEnabled = false; // desktop absent-key default
    bool m_onlineContentEnabled = true;
    bool m_torChatEnabled = false;
    bool m_firstRunCompleted = false;
    bool m_reminderEnabled = false;
    QString m_reminderTime = QStringLiteral("20:00");
    bool m_notificationsEnabled = true;
    bool m_reminderDue = false;
    QString m_reminderMessage;
    QString m_notificationPermissionState = QStringLiteral("unsupported");
    // Whether POST_NOTIFICATIONS was ever requested (persisted in
    // the vault as notification_permission_requested): Android
    // cannot distinguish never-asked from permanently-denied via
    // shouldShowRequestPermissionRationale alone (both false).
    bool m_notificationPermissionRequested = false;
    bool m_notificationPermissionRequestPending = false;
    QTimer m_notificationPermissionPollTimer;
    int m_notificationPermissionPollTicks = 0;
    QDate m_reminderLastFiredDate;
    QTimer m_reminderTimer;
    QTimer m_idleLockTimer;
    QMap<QString, int> m_bestScoreCache; // "game|variant" -> best, per unlock
    bool m_parityStale = true;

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

# Moodboost feature inventory — desktop vs Android (before patch)

> **Superseded 2026-12-27 (JWE DB rewrite):** storage is now desktop's
> single-file JWE vault (`moodboost.jwe`, PBES2-HS512+A256KW, A256GCM)
> via vendored cjose/Jansson + OpenSSL; the pre-JWE database/crypto
> dependencies and their revendor scripts/tests were removed. This
> file is kept as the dated record of the earlier state; current pins
> live in `cmake/MoodboostDependencies.cmake` and
> `third_party/NOTICE.md`.

Slice E, 2026-12-26. Sources: `PLAN.md`, `INTEROPERABILITY_REPORT.md`,
desktop tree (`qml/**`, `src/**`, `moderation/`, `ai_companion/`, `tests/`),
Android pristine tree (`qml/`, `src/`, `data/`, `CMakeLists.txt`,
`third_party/`). Paths below are tree-relative: `D:` desktop, `A:` Android
pristine. Evidence was grep/read-verified in this slice; interop verdicts
cross-checked against INTEROPERABILITY_REPORT.md (not re-derived blindly).

**Status vocabulary (Android before-patch):** `present` = feature usable on
Android with desktop-equivalent behaviour/data; `partial` = exists but
divergent, incomplete, or data preserved-but-invisible; `missing` = no
Android implementation; `desktop-only` = inherently desktop (tray, custom
vault path, window behaviour) — not expected on Android.

**Expected after** assumes PLAN.md constraints: Android QML byte-identical
(ui-hashes-before.txt, 36 files), slices A–D add backend only. A feature
with **no Android UI surface (NONE)** therefore cannot become user-visible
in this restructure; its expected-after is `partial (backend)` unless an
existing Android page already exposes a control the backend can wire into.
That is a coordinator/user decision point, flagged per row, not silently
promised as parity.

**Slice key (PLAN.md):** A build/CMake/Android-opt · B moderation+Tor ·
C companion · D features/data/settings · E this inventory/tests.

## 1. Vault, backup, import/export

| Feature | Desktop evidence | Android before | Android UI surface | Data format shared? | Slice | Expected after |
|---|---|---|---|---|---|---|
| Create vault (passphrase + display name) | D:`qml/auth/VaultSetupPage.qml`, `src/vault/core/VaultService.cpp:324` | present | `qml/AuthPage.qml` | yes — `moodboost.db`+`vault.meta` format 2 | D | present |
| Unlock vault + wrong-passphrase backoff | D:`qml/auth/UnlockPage.qml`, `VaultService.cpp:444-481` | present | `qml/AuthPage.qml` (`vaultBackoffSeconds`) | yes | D | present |
| Welcome / splash / first-run flow | D:`qml/auth/WelcomePage.qml`, `SplashPage.qml` | partial (auth page only, no welcome/splash) | `qml/AuthPage.qml` | `first_run_completed` shared | D | partial (UI frozen) |
| Argon2id KDF (m=131072 KiB, t=3, p=1, salt 16 B, key 32 B; mins 65536/2/1) | D:`src/vault/core/KeyDerivation.h:16-25` | present (identical constants) | NONE (internal) | yes | D | present |
| SQLCipher raw-key pragma `PRAGMA key="x'<64hex>'"`, cipher_memory_security, journal DELETE, synchronous NORMAL, foreign_keys ON | D:`src/vault/core/SecureBuffer.cpp:198-206`, `Database.cpp:94-107` | present (+ Android-only `mmap_size=0`, legacy missing-quote fallback) | NONE | yes | D | present |
| Explicit SQLCipher profile (cipher_compatibility/page/HMAC/kdf_iter) | D: absent (implicit 4.x defaults) | partial (absent both sides — shared risk) | NONE | implicit only | D | present if D pins profile both-compatible; else partial |
| Change passphrase (pending-KDF two-phase rekey + crash recovery) | D:`VaultService.cpp:500-591`, `qml/social/ProfilePage.qml` | present | `qml/MorePage.qml` | yes — `pending` in meta | D | present |
| Lock now / lock on background | D:`src/wellness/services/IdleLockService.*`, MainBridge lock | partial (manual + background lock; no idle timer) | `qml/MorePage.qml`, `qml/Main.qml` | n/a | D | partial→present if D wires auto-lock backend (see settings) |
| Encrypted backup export `.mbbackup` (MBBK u16BE v1, u32BE header ≤65536, KDF JSON, SQLCipher payload) | D:`qml/core/BackupExportDialog.qml`, `VaultService.cpp:26-28,593-665` | present (Downloads/MediaStore path) | `qml/MorePage.qml` | yes, both directions | D | present |
| Encrypted backup import/restore (integrity check, atomic swap, rollback) | D:`qml/core/BackupImportDialog.qml`, `VaultService.cpp:831-873` | present | `qml/MorePage.qml`, `qml/AuthPage.qml` | yes; restore overwrites, never merges | D | present |
| Open existing vault pair from Downloads | D: custom-path open `VaultService.cpp:65-114` | present (fixed names only) | `qml/AuthPage.qml` (`openExistingFromDownloads`) | yes if named `moodboost.db`/`vault.meta` | D | present |
| Custom vault path / custom-named vault / recent vaults | D:`VaultService.cpp:65-114`, `recentVaults` | partial (`recentVaults` property exists; fixed path, rename required) | `qml/AuthPage.qml` | partial | D | desktop-only (custom path); present (fixed pair) |
| Plaintext export | D: ProfileBridge `exportPlaintext` | missing | NONE | n/a (plaintext out) | D | partial (backend only; no UI surface — coordinator decision, privacy-sensitive) |
| Legacy plain-DB import (pre-vault Android / plain rows) | D: n/a desktop-side | present (Android-only migration, flattens newest conversation, skips feedback/cache/history) | `qml/AuthPage.qml` (`legacyPending`) | one-way | D | present |
| Passphrase strength meter | D:`KeyDerivation::evaluatePassphraseStrength` | present | `qml/AuthPage.qml` (`passphraseStrength`) | n/a | D | present |
| Secure wipe / erase everything | D: ProfileBridge `secureWipe` (passphrase + confirmation word) | partial (`wipeAll`, no passphrase/word gate; row-deletes omit feedback/cache/history/ai_*, moot as file removed) | `qml/MorePage.qml` | n/a | D | partial (UI frozen; backend delete-coverage fixable) |
| Single-instance guard | D:`src/app_support/app/SingleInstanceGuard.*` | desktop-only | NONE | n/a | A | desktop-only (Android activity model) |

## 2. Home, moods, journal, analytics, insights

| Feature | Desktop evidence | Android before | Android UI surface | Data format shared? | Slice | Expected after |
|---|---|---|---|---|---|---|
| Home dashboard (greeting, date, streak, today mood) | D:`qml/wellness/HomePage.qml`, `HomeBridge.h:36-55` | present | `qml/HomePage.qml` | derived from `moods` | D | present |
| Quick mood check-in (12 mood keys + valence −2..2) | D:`src/foundation/core/Types.h:24-64`, HomeBridge primary/secondary moods | present (same 12 keys) | `qml/HomePage.qml`, `qml/JournalPage.qml` | yes — epoch-ms, tz_offset_min | D | present |
| Mood journal add/edit/delete + note | D:`qml/wellness/MoodJournalPage.qml`, `MoodRepository.*` | present (`addMood/updateMood/deleteMood`) | `qml/JournalPage.qml` | yes — `moods` table verbatim | D | present |
| Mood reflection (AI) + save reflection + crisis flag | D:`MoodJournalBridge.h:32-39` | present (`reflectMood/saveMoodReflection`, crisis preview) | `qml/JournalPage.qml` | yes — `moods.reflection` | C/D | present |
| Analytics: current/longest streak, total entries, days since first, avg/day | D:`qml/wellness/AnalyticsPage.qml`, `AnalyticsBridge.h:23-30`, `StreakService.*` | present (same properties) | `qml/InsightsPage.qml` | derived, same rules | D | present |
| Mood distribution (pie) | D:`qml/wellness/MoodPieChart.qml` | present (`moodCounts`, in-page chart) | `qml/InsightsPage.qml` | derived | D | present |
| Mood trend chart | D:`qml/wellness/MoodTrendChart.qml` | present (`trend7`) | `qml/InsightsPage.qml` | derived | D | present |
| Recent entries in analytics | D:`AnalyticsBridge recentEntries` | present (`moodEntries`) | `qml/InsightsPage.qml` | yes | D | present |
| Milestones / next milestone | D:`HomeBridge milestones/nextMilestone` | partial (streak achievements exist; no milestone list surface) | `qml/HomePage.qml` (streak only) | derived | D | partial (backend) |
| Home suggestions (mood-based archive suggestions) | D:`HomeBridge suggestions*`, `RecommendationService.*` | partial (library search by mood on Home; no recommendation service) | `qml/HomePage.qml` (`searchLibrary`) | n/a online | D | partial |
| Support banner on Home (dismissible, `support_banner_dismissed_at_ms`) | D:`HomeBridge supportBannerVisible` | missing | NONE | setting preserved, unused | D | partial (backend) |
| Quick check-in shortcut / navigation intents | D: MainBridge `requestQuickCheckIn`, `navigateTo` | partial (tab navigation only) | `qml/Main.qml` | n/a | D | partial (UI frozen) |

## 3. Tasks + Pomodoro

| Feature | Desktop evidence | Android before | Android UI surface | Data format shared? | Slice | Expected after |
|---|---|---|---|---|---|---|
| Task CRUD (title, notes, due date ISO, priority 0–2, tags) | D:`qml/content/TasksPage.qml`, `TaskEditDialog.qml`, `TaskRepository.*` | present (`addTaskFull/updateTask/deleteTask`) | `qml/TasksPage.qml` | yes — `tasks` verbatim | D | present |
| Toggle complete, reorder (sort_order), filters/search/sort | D:`TasksBridge moveTask/setSortMode/setViewFilter` | present (`toggleTask/reorderTasks`, in-QML filter/search) | `qml/TasksPage.qml` | yes | D | present |
| Quick-add task | D:`TasksBridge submitQuickAdd/quickAddText` | present (in-QML add) | `qml/TasksPage.qml` | yes | D | present |
| Pomodoro 25/5/15 + cycles + focus task | D:`TasksBridge togglePomodoro/resetPomodoro` | present (implemented in QML, `TasksPage.qml:25-30,188-239`) | `qml/TasksPage.qml` | n/a (not persisted either side) | D | present |
| Task drafts (`draft_<key>` settings) | D: MainBridge `setDraft/draft/clearDraft` (`MainBridge.cpp:1113-1158`) | missing | NONE | settings preserved, unused | D | partial (backend) |

## 4. Gratitude + affirmations

| Feature | Desktop evidence | Android before | Android UI surface | Data format shared? | Slice | Expected after |
|---|---|---|---|---|---|---|
| Gratitude journal (prompt + response, history) | D:`qml/games/GratitudeJournal.qml`, `GratitudeRepository.*`, `GratitudeLogic.*` | present (`addGratitude`, entries) | `qml/GratitudePage.qml` | yes — `gratitude_entries` verbatim | D | present |
| Gratitude prompts (60) | D:`resources/content/gratitude_prompts.json` (60) | present (60, canonically identical) | `qml/GratitudePage.qml` | bundled content | D | present |
| Gratitude AI reflection | D: GratitudeBridge `reflect` | present (`reflectGratitude`) | `qml/GratitudePage.qml` | yes — `gratitude_entries.reflection` | C/D | present |
| Daily affirmation + refresh (300 texts) | D:`AffirmationService.*`, `resources/content/affirmations.json` (300) | present (300; 1/300 texts differ) | `qml/HomePage.qml` (`dailyAffirmation/refreshAffirmation`) | bundled content | D | present (reconcile 1 text) |
| Bangla affirmations | D: via language setting + translations | partial (`data/affirmations_bn.json`, follows phone locale not vault language) | `qml/HomePage.qml` | bundled, Android-only file | D | partial→present if D ties to vault language |
| AI-generated affirmation (`affirmationFromAi/Busy`) | D:`HomeBridge.h:43-44` | missing | NONE | n/a | C | partial (backend) |

## 5. Games, breathing, achievements, game audio

| Feature | Desktop evidence | Android before | Android UI surface | Data format shared? | Slice | Expected after |
|---|---|---|---|---|---|---|
| Games hub / tool cards | D:`qml/games/GamesPage.qml`, `ToolCard.qml` | present | `qml/CalmPage.qml` | n/a | D | present |
| 2048 | D:`qml/games/Game2048.qml`, `Board2048.*` | present | `qml/Game2048Page.qml` | yes — `game_stats` (`game2048`→`2048` normalized) | D | present |
| Snake | D:`qml/games/SnakeGame.qml`, `SnakeLogic.*` | present | `qml/SnakePage.qml` | yes | D | present |
| Tetris | D:`qml/games/TetrisGame.qml`, `TetrisEngine.*` | present | `qml/TetrisPage.qml` | yes | D | present |
| Memory match | D:`qml/games/MemoryMatchGame.qml`, `MemoryMatchLogic.*` | present | `qml/MemoryPage.qml` | yes (best_time_ms) | D | present |
| Minesweeper (difficulties/variants) | D:`qml/games/MinesweeperGame.qml`, `MinesweeperBoard.*` | present (beginner/intermediate/… variants) | `qml/MinesweeperPage.qml` | yes (variant column) | D | present |
| Tic-tac-toe (match record W/L/D) | D:`qml/games/TicTacToeGame.qml`, `TicTacToeEngine.*` | present (`matchRecord/recordOutcome`) | `qml/TicTacToePage.qml` | yes (wins/losses/draws) | D | present |
| Breathing exercise (patterns) | D:`qml/games/BreathingExercise.qml`, `BreathingLogic.*` | present | `qml/BreathingPage.qml` | n/a | D | present |
| Achievements (15 IDs: streak_3/7/14/30/60/100/365, snake_100/500, tetris_1000, memory_fast, minesweeper_win, …) | D:`AchievementRepository.*`, GamesBridge achievements | present (same IDs, "15" in CalmPage) | `qml/AchievementsPage.qml`, `qml/CalmPage.qml` | yes — `achievements` verbatim | D | present |
| Game stats persistence (high score/best time/variant) | D:`GameStatsRepository.*` | present (+ legacy `best_<game>` settings fallback) | game pages | yes | D | present |
| Game mood tuning (`game_mood_tuning` setting) | D:`src/games_logic/games/logic/GameMoodTuning.h`, ProfileBridge | partial (Snake/Tetris read moodEntries in QML; setting unused) | `qml/SnakePage.qml`, `qml/TetrisPage.qml` | setting preserved | D | partial→present (backend gate) |
| Game sounds (chime/clear/click/gameover/pickup/win .wav) | D:`resources/sounds/*.wav` (6, 143,586 B), `GameAudio.cpp` QSoundEffect | missing (no Multimedia/SoundEffect in Android CMake/QML) | NONE | bundled assets absent | A/D | partial (backend+assets; no UI toggle surface) |

## 6. Library / content / player

| Feature | Desktop evidence | Android before | Android UI surface | Data format shared? | Slice | Expected after |
|---|---|---|---|---|---|---|
| Internet Archive search (texts/audio/movies) | D:`qml/content/LibraryPage.qml`, `ArchiveService.*`, `ContentRepository.*` | present (online-only) | `qml/LibraryPage.qml`, `qml/HomePage.qml` | n/a online | D | present |
| Category/format filters, search query, sort | D:`LibraryBridge.h:40-44` | partial (mood-key search; no category/format filters) | `qml/LibraryPage.qml` | n/a | D | partial (backend; UI frozen) |
| Online-content opt-in gate (`online_content_enabled`) | D: ProfileBridge `onlineContentEnabled`, LibraryBridge `enableOnlineContent` | missing (search always available) | NONE | setting preserved | D | partial (backend gate; privacy-relevant) |
| Suggested searches (`suggestSearches`, canSuggest) | D:`LibraryBridge.h:46-48` | missing | NONE | n/a | D | partial (backend) |
| Item detail dialog + readable text extraction | D:`qml/content/LibraryItemDialog.qml`, LibraryBridge detailText* | missing (openUrl external) | `qml/LibraryPage.qml` (external open only) | n/a | D | partial (backend) |
| Favorites (persisted, `cached_content.is_favorite`) | D:`ContentRepository.cpp:15-296`, LibraryBridge favorites/toggleFavorite | missing (table created, never read/written) | NONE | rows preserved, invisible | D | partial (backend; favorites don't surface without UI) |
| Content cache (30-day TTL, expires_at) | D:`ContentRepository.*`, `cached_content` indexes | missing | NONE | rows preserved | D | partial (backend) |
| Content history (`content_history`) | D:`ContentRepository.*` | missing | NONE | rows preserved | D | partial (backend) |
| In-app player (audio/video, seek, volume, position/duration) | D:`qml/content/PlayerView.qml`, `PlayerBridge.h` (QMediaPlayer) | missing (no QtMultimedia in Android CMake) | NONE | n/a | A/D | partial at best (needs Multimedia module + UI surface that does not exist) |
| Calming audio shortcut | D: MainBridge `requestCalmingAudio`, LibraryBridge `filterToAudio` | missing | NONE | n/a | D | partial (backend) |
| Thumbnails | D: HomeBridge `requestThumbnail` | partial (library items carry data; no thumbnail service) | `qml/LibraryPage.qml` | n/a | D | partial |

## 7. Feedback + reminders

| Feature | Desktop evidence | Android before | Android UI surface | Data format shared? | Slice | Expected after |
|---|---|---|---|---|---|---|
| Feedback dialog (category, 1–5 rating, message) | D:`qml/social/FeedbackDialog.qml`, `FeedbackRepository.cpp:16-73` | missing (table created, never read/written) | NONE | rows preserved, invisible | D | partial (backend) |
| Feedback send-by-email | D: FeedbackBridge `sendByEmail` | missing | NONE | n/a | D | partial (backend) |
| Daily reminder (enabled + time) | D:`ReminderService.cpp:14-66`, ProfileBridge `dailyReminderEnabled/reminderTime` | missing (no notifications code) | NONE | settings preserved (`daily_reminder_enabled`, `reminder_time`) | D/A | partial (backend; Android notification permission/manifest = A) |
| Notifications enabled setting | D: SettingsRepository `notifications_enabled` | missing | NONE | setting preserved | D | partial (backend) |


## 8. Companion AI (model, download, safety, history)

| Feature | Desktop evidence | Android before | Android UI surface | Data format shared? | Slice | Expected after |
|---|---|---|---|---|---|---|
| Companion chat UI + streaming partial text | D:`qml/social/CompanionPage.qml`, `CompanionBridge.h` | present (`sendCompanion`, `partialText`) | `qml/CompanionPage.qml` | history split (below) | C | present |
| Model identity: Qwen3.5-0.8B Q4_K_M, 532,517,120 B, SHA bd258782… | D:`ai_companion/core/CompanionConfig.h:7-17`, `resources/ai/models.json` | partial — different model: SmolLM2-1.7B, 1,055,609,536 B, SHA decd2598…, 3 GiB RAM gate (`data/ai_models.json`) | `qml/CompanionPage.qml` | no — re-download per device, name/size/SHA gate | C | present (desktop Qwen profile per PLAN) |
| Model download (resume, retry, fsync, free-space margin, SHA verify) | D:`ai_companion/core/CompanionDownloader.*`, CompanionConfig retry/fsync constants | partial (segmented download + .part resume exist; reliability differs) | `qml/CompanionPage.qml` | file not in vault/backup | C | present (desktop reliability adapted) |
| Download pause/resume/cancel/delete model, import local GGUF | D: ProfileBridge pause/resume/cancel/delete, `importLocalGguf` | partial (cancel only; no pause/resume/delete/import surface) | `qml/CompanionPage.qml` (cancel) | n/a | C | partial→present backend; UI limited to existing controls |
| Download gate / confirmation text | D:`ai_companion/qml/CompanionDownloadGate.qml` | partial (in-page status) | `qml/CompanionPage.qml` | n/a | C | partial (UI frozen) |
| Context/threads profile (desktop 4096, mobile 2048; threads 2–4 mobile) | D:`CompanionConfig.h` kAndroid/kDesktopContextSize | partial (own constants; inactivity unload 10 min vs desktop 3 min) | NONE | n/a | C | present (desktop config, Android context) |
| Multi-conversation history (create/rename/delete/select, titles) | D:`AIChatRepository.cpp:15-183`, CompanionBridge conversations* | missing (flat log, LIMIT 100 display) | NONE (single list only) | **split** — `companion_messages` vs `ai_conversations/ai_messages` | C/D | partial (migration + backend; no conversation-list UI) |
| Chat history persistence + clear | D:`ai_messages`, `clearAiChatHistory` | partial (`companion_messages`, `clearChat` clears only Android table) | `qml/CompanionPage.qml` | split; delete on one side leaves other copy | C/D | present if migration+dual-clear land (see tests/test_companion_migration.py) |
| `ai_enabled` gate | D: ProfileBridge/CompanionBridge `aiEnabled` | missing (companion always available) | NONE | setting preserved, not gating | D | partial (backend gate) |
| `ai_save_history` gate | D: CompanionBridge `saveHistory` | missing (always saves) | NONE | setting preserved | C/D | partial (backend gate) |
| `ai_model_profile` selection | D: ProfileBridge aiProfiles/aiProfileIndex | partial (`selectProfile`, single profile) | `qml/CompanionPage.qml` | setting name differs in effect | C | present (single desktop profile) |
| Safety pipeline: crisis classifier + deterministic crisis/approved templates | D: weaker — substring crisis list (69 strings en/es/bn), 17-phrase blocklist (`src/ai_helpers/ai/SafetyFilter.cpp:18-145`, `resources/ai/crisis_phrases.json`) | present and stronger (classifier, templates, Banglish/Hindi/Hinglish superset 251 strings, 26+6 blocklist patterns, injection + language gate; `src/SafetyFilter.*`, `src/CrisisClassifier.*`, `data/safety_classifier.json`) | `qml/CompanionPage.qml` (crisisAlert) | data divergent — superset merge required, do not downgrade Android | C | present (superset; desktop is the weaker side here) |
| Output blocklist / safe fallback | D:`resources/ai/output_blocklist.json` (18 strings) | present (33 strings incl. patterns) | NONE | divergent | C | present (superset) |
| System prompt / no-advice / English-only gate | D:`PromptBuilder.cpp:126-141` (short prompt) | partial (strict prompt + language gate; different replies) | NONE | n/a | C | partial (align prompt; keep Android safety gates) |
| Mood/gratitude reflection via companion | D: journal/gratitude bridges | present | `qml/JournalPage.qml`, `qml/GratitudePage.qml` | yes | C | present |
| Generation cancel / timeout fail-closed | D:`CompanionEngine.*`, stopGeneration | present (`cancelGeneration`, 180 s timer) | `qml/CompanionPage.qml` | n/a | C | present |

## 9. ChatGuard moderation

| Feature | Desktop evidence | Android before | Android UI surface | Data format shared? | Slice | Expected after |
|---|---|---|---|---|---|---|
| Stage-1 linear model asset (CGM1 v1, 80,000 features, 1,280,056 B, nudge 0.45 / block 0.85) | D:`moderation/assets/chatguard_stage1.bin`, `moderation/core/Stage1LinearModel.h:26-27` | missing (no asset, no code) | NONE | n/a | B | present (asset bundled; rcc zstd ~898 KB per desktop CMake note) |
| Normalizer (Bangla/Banglish/English folding, evasion) | D:`moderation/core/Normalizer.*`, golden tests | missing | NONE | n/a | B | present |
| FastRules (flood/spam/blocklist file) | D:`moderation/core/FastRules.*` | missing | NONE | optional blocklist file | B | present |
| Contact-info guard (link/phone/email, incl. Banglish) | D:`moderation/core/ContactInfoGuard.*`, 70 contact cases | missing anywhere on Android | NONE | n/a | B | present |
| ModerationEngine moderate() in+out, fail-closed | D:`moderation/core/ModerationEngine.cpp:53-116` | missing (Tor send = sanitize/truncate only) | NONE | n/a | B | present |
| Moderation banner / notice / dismiss | D:`moderation/qml/ModerationBanner.qml`, TorChatBridge moderationNoticeText | missing | NONE (TorChatPage has status text only) | n/a | B | partial (backend notice via existing status surface) |
| Moderation model download/install state | D: ProfileBridge moderationModel* | missing | NONE | n/a | B | desktop-only if asset bundled; else partial |
| Stage-2 ONNX (optional, OFF by default) | D:`moderation/core/Stage2OnnxModel.*`, `CHATGUARD_ENABLE_STAGE2=OFF` | missing | NONE | n/a | B | desktop-only (PLAN: no Stage2/ONNX on Android) |
| Chat-moderation JSON rules | D:`resources/ai/chat_moderation.json` (20,254 B) | missing | NONE | n/a | B | present if B ports data; else partial |

## 10. Tor chat

| Feature | Desktop evidence | Android before | Android UI surface | Data format shared? | Slice | Expected after |
|---|---|---|---|---|---|---|
| Tor bootstrap + IRC join (OFTC onion:6667, `#moodboost-community`, SOCKS5h) | D:`src/tor/services/TorChatService.cpp:21,76-138`, `TorDaemonManager.*` | present (bundled libtor.so in-process, same defaults hardcoded) | `qml/TorChatPage.qml` | wire protocol yes | B | present |
| Send/receive, 400-char cap, sanitize, CTCP handling | D:`TorChatService.cpp:421-422` | present | `qml/TorChatPage.qml` | yes | B | present |
| Ephemeral nickname + rotate | D: TorChatBridge nickname/rotateAlias | present (`rotateNickname`) | `qml/TorChatPage.qml` | no identity keys either side | B | present |
| Participants list | D: TorChatBridge participants | present | `qml/TorChatPage.qml` | n/a | B | present |
| RAM-only history (cap 500 desktop / 200 Android) | D: TorChatBridge messagesModel | partial (cap 200) | `qml/TorChatPage.qml` | never persisted either side | B | present (align cap) |
| Outgoing moderation (ChatGuard + contact-info) | D:`TorChatBridge.cpp:1003-1062` | missing | NONE | asymmetry: Android sends what desktop blocks | B | present |
| Incoming moderation (hide/placeholder) | D:`TorChatBridge.cpp:878-1082` | missing (shows everything) | NONE | asymmetry | B | present (placeholder via existing message list) |
| 7-day chat lock (category + until text) | D: TorChatBridge chatLocked*, ProfileBridge torChatLocked* | missing (lock bypassable via Android) | NONE | lock state settings | B | partial→present backend; notice via status text |
| Mute sender (persisted `tor_chat_muted_senders`) | D: TorChatBridge mute/unmute/isSenderMuted | missing | NONE | setting preserved | B | partial (backend; no UI control) |
| Block sender (persisted `tor_chat_blocked_senders`) | D: TorChatBridge block/unblock/isSenderBlocked | missing | NONE | setting preserved | B | partial (backend; no UI control) |
| Tor settings (socks host/port, onion host/port/TLS, enabled) | D: ProfileBridge torSocks*/torOnion*/torChatEnabled, SettingsRepository | missing (hardcoded; `tor_chat_enabled` not gating) | NONE | settings preserved; desktop change silently splits room | B/D | partial (backend reads settings; no UI) |
| Tor setup lifecycle (one-click setup, update, remove, stop, proxy test) | D: ProfileBridge oneClickTor*/updateTor/removeTor/testTorProxy | partial (bundled libtor, start/disconnect only) | `qml/TorChatPage.qml` | n/a | B | desktop-only (setup/update/remove); present (start/stop) |
| Tor drafts | D: MainBridge draft_* (shared draft system) | missing | NONE | settings preserved | B/D | partial (backend) |
| Crisis support surfacing in Tor chat | D: TorChatBridge crisisSupportVisible | missing | NONE | n/a | B/D | partial (backend) |
| Clear messages / end session | D: TorChatBridge clearMessages/endSession | partial (disconnect only) | `qml/TorChatPage.qml` | n/a | B | partial→present backend |

## 11. Profile, settings, support

| Feature | Desktop evidence | Android before | Android UI surface | Data format shared? | Slice | Expected after |
|---|---|---|---|---|---|---|
| Display name | D: ProfileBridge displayName | present | `qml/MorePage.qml`, `qml/HomePage.qml` | yes — `display_name` (1 of only 2 shared setting keys) | D | present |
| Change passphrase (settings) | D: ProfileBridge changePassphrase | present | `qml/MorePage.qml` | yes | D | present |
| Theme system/light/dark | D: MainBridge themeMode/cycleTheme/selectThemeMode | partial (dark/light toggle only; `system` not honored and overwritten on toggle; redundant `ui_dark`) | `qml/MorePage.qml` (dark toggle) | meta `ui.theme` round-trips | D | partial (backend honor system; UI toggle unchanged) |
| Language en/bn/es (UI translations) | D:`translations/moodboost_{en,bn,es}.ts`, MainBridge languageCode | missing (hardcoded English UI; meta value ignored) | NONE | meta `ui.language` round-trips, no effect | D/A | partial (backend/translations bundled; QML strings frozen English — full parity needs UI change) |
| Text scale 85–150% | D: MainBridge textScale, meta clamp 85–150 | missing (meta value ignored, no scaling) | NONE | meta `ui.text_scale` round-trips | D | partial (backend; frozen QML font sizes) |
| Reduce motion | D: MainBridge reduceMotion, `reduce_motion` setting | missing | NONE | setting preserved | D | partial (backend) |
| Auto-lock minutes (`auto_lock_minutes`) | D: ProfileBridge autoLockMinutes, IdleLockService | missing | NONE | setting preserved | D | partial (backend timer) |
| Lock on minimize (`lock_on_minimize`) | D: ProfileBridge lockOnMinimize | partial (background lock always on) | NONE | setting preserved | D | partial (backend) |
| Close to tray (`close_to_tray`) + tray icon/messages | D: ProfileBridge closeToTray, MainBridge tray* | desktop-only | NONE | setting preserved | — | desktop-only |
| Helpline country choice + prompt (`helpline_country*`) | D: ProfileBridge helplineCountry*, SupportBridge | missing (all countries listed) | `qml/SupportPage.qml` (unfiltered list) | setting preserved | D | partial (backend filter) |
| Support dialog: countries, emergency, services, fallback | D:`qml/wellness/SupportDialog.qml`, `resources/content/helplines.json` (12 countries) | present (12 countries; BD 3 services vs desktop 1, CA number differs — reconcile, do not invent numbers) | `qml/SupportPage.qml` | bundled content divergent | D | present (reconciled data) |
| Crisis alert / dismiss | D: companion/journal crisisSupportVisible | present (`crisisAlert/dismissCrisisAlert`) | `qml/CompanionPage.qml` | n/a | C/D | present |
| About dialog (version, license, credits) | D:`qml/core/AboutDialog.qml` | present (About + Contributors in More) | `qml/MorePage.qml` | n/a | D | present (version string update = A) |
| Debug info + copy | D: MainBridge debugInfo | present (`debugInfoText`, copy) | `qml/MorePage.qml` | n/a | D | present |
| Settings autosave / load-into-UI / general settings save | D: ProfileBridge saveGeneralSettings/autoSaveError | partial (immediate setters for name/theme only) | `qml/MorePage.qml` | 27 desktop setting patterns vs 4 Android; shared exactly `display_name`, `first_run_completed` | D | partial (backend settings parity) |
| Window theme / minimize detection / handle close | D: MainBridge applyWindowTheme/handleWindowClose | desktop-only | NONE | n/a | — | desktop-only |

## 12. Translations, fonts, sounds, platform/build

| Feature | Desktop evidence | Android before | Android UI surface | Data format shared? | Slice | Expected after |
|---|---|---|---|---|---|---|
| UI translations en/bn/es (.ts, 569,176 B total) | D:`translations/*.ts` (3) | missing (no .ts/.qm, English QML) | NONE | n/a | A/D | partial (see language row) |
| Fonts Inter (4) + NotoSansBengali (4), 2,263,183 B | D:`resources/fonts/*.ttf`, Theme.fontFamily | missing (system font; monospace only in debug) | NONE | n/a | A | partial (bundling possible; frozen QML sets no family except debug) |
| Icons (nav/ui/readme SVG sets) | D:`resources/icons/**` | partial (emoji/text UI, app_logo.png only) | all pages (emoji) | logo identical hash | A | partial (UI frozen) |
| App logo / launcher icon | D:`resources/icons/app_logo.png` | present (byte-identical logo; launcher png in manifest) | `qml/assets/app_logo.png` | yes | A | present |
| Sounds (see §5 game sounds) | D:`resources/sounds/` | missing | NONE | n/a | A/D | partial |
| Qt version / C++ standard | D: Qt 6.12.0 EXACT, C++23, Clang gate | partial — Qt ≥6.5 floor, built 6.8.3, C++17 (vault C++20) | n/a | n/a | A | present (6.12.0 exact + C++23 per PLAN/user clarification) |
| llama.cpp pin | D: v1.2.0 + libc++ patch (`cmake/MoodboostDependencies.cmake:69-109`) | partial — b13023, comment falsely claims same pin (`CMakeLists.txt:34,53`) | n/a | n/a | A/C | present (desktop v1.2.0) |
| Tests in tree | D:`tests/tst_{ai,games,qml,security,services_and_streaks,tor_chat}.cpp`, `moderation/tests/`, `ai_companion/tests/` | missing (no tests/ in pristine) | n/a | n/a | B/C/E | partial (B/C/E host tests; full QtTest needs build host) |
| Packaging (AppImage/NSIS/metainfo) | D:`packaging/{linux,windows}` | partial (APK via build-apk.ps1/CI; manifest version 1.0.0/code1 vs CMake 1.1.0/code2) | n/a | n/a | A | present (APK; reconcile version strings) |


## 13. Headline counts (Android before-patch, 132 inventoried features)

| Status | Count | Share |
|---|---:|---:|
| present | 53 | 40% |
| partial | 30 | 23% |
| missing | 46 | 35% |
| desktop-only | 3 | 2% |

Reading: the vault/data core and the main wellness loop (moods, tasks,
gratitude, games, achievements, analytics) are already at parity. The
missing mass is concentrated in ChatGuard/Tor moderation (B), companion
history/model/settings gates (C), and library/feedback/reminders/settings
backend (D) — plus a set of features whose Android UI surface is NONE and
which, under the byte-identical-QML rule, can only reach
`partial (backend)` in this restructure (favorites/history/feedback UI,
player, mute/block controls, language/text-scale application, plaintext
export). Coordinator should confirm with the user whether backend-only
parity is acceptable for those, or whether a later UI-unfreeze pass is
planned. Counts are reproducible: status is the first word of column 3 of
every §1–§12 row.

## 14. Android optimization baseline (measured in this VM, pristine tree)

All sizes are raw bytes on disk in the pristine tree, measured 2026-12-26.
APK figures are **estimates** (labelled); no APK was built here.

### 14.1 Tree sizes

| Tree / subtree | Files | Bytes |
|---|---:|---:|
| Android pristine total | 327 | 53,528,350 |
| `third_party/` | 259 | 50,554,460 (94.4% of tree) |
| `third_party/openssl/` | 173 | 23,236,691 |
| `third_party/botan/` | 79 | 9,820,832 |
| `third_party/sqlcipher/` | 4 | 9,987,412 |
| `third_party/tor/` | 2 | 7,509,364 |
| `docs/screenshots/` (not shipped) | 10 | 2,202,017 |
| `src/` | 15 | 328,762 |
| `qml/` (24 .qml + logo) | 25 | 289,266 |
| `data/` (10 JSON) | 10 | 81,764 |
| `android/` | 2 | 9,207 |
| Desktop total (reference) | 356 | 6,677,840 |
| Desktop `resources/` (fonts 2,263,183; sounds 143,586) | 78 | 2,532,653 |
| Desktop `moderation/` (asset 1,280,056) | 36 | 1,724,468 |

### 14.2 third_party payload breakdown (what actually ships vs build-only)

| Component | On disk | Ships in APK? | Note |
|---|---:|---|---|
| OpenSSL arm64 `libcrypto.so` ×3 copies (`.so`, `.so.3`, `_3.so`, byte-identical) | 17,179,224 | 2 of 3 copies: `libcrypto.so` + `libcrypto_3.so` = 11,452,816 (CMakeLists.txt:198 QT_ANDROID_EXTRA_LIBS) | `.so.3` copy never extracted by installer (CMake comment) — dead weight in repo, not APK |
| OpenSSL arm64 `libssl.so` ×3 copies (byte-identical) | 3,434,448 | 2 of 3: 2,289,632 | same |
| OpenSSL headers | 2,623,019 (167 files) | no (build-only) | |
| Botan `libbotan-3.a` | 9,190,518 | linked statically into app .so, dead-stripped portion unknown | headers 629,003 build-only |
| SQLCipher `sqlite3.c` amalgamation | 9,301,786 (+ `sqlite3.h` 646,009) | compiled in, size after -Os/strip unknown | |
| Tor `libtor.so` | 7,508,592 | yes, as-is | largest single shipped native lib after OpenSSL crypto |
| **QT_ANDROID_EXTRA_LIBS total (tor+ssl+crypto+ssl_3+crypto_3)** | | **21,251,040 raw** | before APK zip compression; .so files compress poorly |

### 14.3 Resource payload (qml/data)

`qml/` 289,266 B + `data/` 81,764 B = **371,030 B raw** embedded via
`qt_add_resources`/`qt_add_qml_module` (CMakeLists.txt:121-168), before rcc
compression. Largest QML: TasksPage 33,882; InsightsPage 26,553;
TetrisPage 23,522; JournalPage 22,059; HomePage 21,645. Largest data:
affirmations.json 37,211; crisis_phrases.json 9,148; approved_responses
8,409. Post-merge additions to budget: ChatGuard asset 1,280,056 B raw
(~898,290 B zstd-compressed in rcc per desktop moderation/CMakeLists.txt
comment), safety-superset JSON growth, translations/fonts/sounds only if
A/D choose to bundle them (fonts alone would add 2,263,183 B raw — the
single biggest optional resource; sounds 143,586 B).

### 14.4 Largest files (pristine)

`third_party/sqlcipher/sqlite3.c` 9,301,786 · `botan/lib/libbotan-3.a`
9,190,518 · `tor/libtor.so` 7,508,592 · `openssl/arm64-v8a/libcrypto.so`
(×3) 5,726,408 each · `libssl.so` (×3) 1,144,816 each ·
`sqlcipher/sqlite3.h` 646,009. First-party largest: `src/AppController.cpp`
and `src/Database.cpp` dominate `src/` (328,762 B total).

### 14.5 Estimated APK payload inputs (ESTIMATE — no APK built in this VM)

| Input | Raw bytes | Basis |
|---|---:|---|
| QT_ANDROID_EXTRA_LIBS (tor+OpenSSL×2 names) | 21,251,040 | exact file sizes; ships uncompressed-ish in APK (zip deflate on .so typically 40–60% saving, device extractNativeLibs dependent) |
| App .so (Qt Quick app + llama/ggml static + SQLCipher + Botan + first-party) | unknown | llama.cpp fetched at build time, not in tree; cannot estimate honestly from pristine alone |
| Qt runtime libs (Core/Gui/Quick/QuickControls2/Network + QML plugins, arm64) | unknown | depends on Qt 6.12.0 kit + androiddeployqt pruning (slice A) |
| Embedded resources (qml+data+logo) | 371,030 raw | rcc-compressed in app .so |
| ChatGuard asset (post-merge) | 1,280,056 raw / ~898,290 compressed | desktop rcc measurement |
| Companion model | 0 in APK | downloaded post-install: 532,517,120 B desktop Qwen (vs 1,055,609,536 B current SmolLM2) |

Honest bottom line: extra-libs alone put a ~21 MB raw floor under the APK
before Qt/llama; the companion-model switch halves the post-install
download. Any tighter APK number requires slice A's actual Qt 6.12 build.

### 14.6 Startup-path inspection (eager work before first frame)

`src/main.cpp` (whole file): message handler, `QT_QUICK_CONTROLS_STYLE=
Material`, QGuiApplication, **`AppController controller;` constructed
before the QML engine loads Main** — so everything below is on the
cold-start path, before unlock:

| # | Eager work | Evidence |
|---|---|---|
| 1 | TorChat + AiCompanion constructed | `src/AppController.cpp:479-480` |
| 2 | AiCompanion worker thread started immediately | `src/AiCompanion.cpp:286-293` (`m_thread.start()`) |
| 3 | AiCompanion profiles loaded + refreshed; RAM/downloaded checks; possible auto-resume download scheduled at +1.5 s | `src/AiCompanion.cpp:304-317` |
| 4 | QNetworkAccessManager created | `src/AppController.cpp:483` |
| 5 | Mood definitions built | `src/AppController.cpp:485-496` |
| 6 | Bundled content parsed: affirmations (300) + affirmations_bn + gratitude prompts (60) | `src/AppController.cpp:498,544-574` |
| 7 | Helplines parsed (12 countries) | `src/AppController.cpp:499,576-596` |
| 8 | SafetyFilter member constructed → loads crisis phrases/approved/blocklist/classifier data | `src/AppController.h:295`, `src/SafetyFilter.cpp:77-117` |
| 9 | vault.meta UI prefs read; legacy-DB probe (stat + header check) | `src/AppController.cpp:503-516` |
| 10 | Daily affirmation + gratitude prompt computed; `reload()` (no-op pre-unlock) | `src/AppController.cpp:529-535,634-660` |

Not eager (good): no DB open, no Argon2id, no model load, no Tor bootstrap
before unlock/first frame. Optimization candidates for A/D (behaviour-
preserving, no UI change): defer AiCompanion thread/profile load and
SafetyFilter data load until companion first use or post-unlock; defer
affirmations_bn/helplines parse until needed. Each is a startup/RAM win on
cheap devices but must not delay crisis replies once chat opens.

## 15. Deprecated-API / old-library audit (user clarification)

User instruction: *"Dont use old libraries functions or deprecated things.
Always use latest stable. Follow the desktop qt version and package
libraries where matched."* Audit of the Android pristine tree against that
rule; desktop is the pin reference where matched.

### 15.1 Version-pin table

| Component | Desktop pin (evidence) | Android pristine (evidence) | Latest-stable note |
|---|---|---|---|
| Qt | **6.12.0 EXACT** (`CMakeLists.txt:86,107-108`; also moderation/ai_companion CMake) | floor ≥6.5 (`CMakeLists.txt:23`), CI/local kit **6.8.3** (`.github/workflows/build.yml:36,76,85`) | Follow desktop: 6.12.0 exact (slice A). Do not float to a newer Qt than desktop. |
| C++ | **C++23** (`CMakeLists.txt:10`, `cmake/MoodboostCompiler.cmake:20`) | C++17 app, C++20 vault lib (`CMakeLists.txt:16,90-102`) | C++23 to match desktop (slice A); llama v1.2.0 libc++ patch may be needed. |
| Compiler | Clang required, `-Werror=deprecated-declarations`, `QT_DISABLE_DEPRECATED_UP_TO=0x060C00` (`cmake/MoodboostCompiler.cmake:6,106,113`) | NDK r26 clang via Qt toolchain, no deprecated-API gate | Add desktop's deprecated gate on Android (slice A) so this audit stays green. |
| llama.cpp | **v1.2.0** + patch (`cmake/MoodboostDependencies.cmake:69-109`) | **b13023** zip, comment falsely claims "same pinned tag" (`CMakeLists.txt:34,53`) | Follow desktop v1.2.0 (PLAN flag; slices A/C). |
| Botan | ≥3.0, system/vcpkg unpinned (`cmake/MoodboostDependencies.cmake:15`, `vcpkg.json`) | vendored **3.9.0** (`third_party/botan/include/botan/build.h:24-34`) | Desktop is unpinned — "where matched" cannot be verified; coordinator should pin one Botan version both sides (latest stable 3.x at build time) rather than leave desktop floating. |
| SQLCipher / SQLite | system/vcpkg unpinned, strict locator (`cmake/FindSQLCipher.cmake`, `vcpkg.json`) | vendored amalgamation, SQLite **3.46.1** (`third_party/sqlcipher/sqlite3.h:149`) | Same: pin explicitly both sides; profile pragmas (§1) matter more than patch version for interop. |
| OpenSSL | ≥3.0 (`cmake/MoodboostDependencies.cmake:11`), unpinned above | vendored **3.3.2** (`third_party/openssl/include/openssl/opensslv.h:77`) | Pin one 3.x both sides; Android copies ×3 names (§14.2). |
| SQLiteCpp | 3.3.2 FetchContent (`cmake/MoodboostDependencies.cmake:36-41`) | not used (raw sqlite3 C API) | Android-only difference, acceptable; no old-library issue. |
| Tor | system/daemon-managed (`TorDaemonManager.*`) | tor-android **0.4.9.18.1** (`third_party/tor/NOTICE.md`) | Check for newer tor-android stable at merge time (slice B/A); cannot verify latest from tree alone. |
| ONNX Runtime (Stage2) | optional, OFF, unpinned (`moderation/CMakeLists.txt:14,94-99`) | absent | Stays absent on Android (PLAN). |
| Android SDK/NDK/JDK | n/a | target/min SDK 35/28, build-tools 35.0.0 (`CMakeLists.txt:203-205`), NDK 26.3.11579264, JDK 17 (`.github/workflows/build.yml:37,47`) | Qt 6.12.0's supported NDK/JDK combo governs (slice A to confirm); do not bump independently of Qt. |
| CMake | ≥3.21 | ≥3.21 (`CMakeLists.txt:8`) | Matched floor; fine. |
| App version | 2.0.1 | 1.1.0/code 2 CMake vs 1.0.0/code 1 manifest (`android/AndroidManifest.xml:3-4`) | Reconcile (slice A). |

### 15.2 Deprecated / legacy API grep (Android pristine `src/`, `qml/`)

Clean (no hits): `QRegExp`, `SIGNAL(`/`SLOT(` string connects,
`Q_FOREACH`/`foreach`, `QString::SkipEmptyParts` (already `Qt::SkipEmptyParts`,
e.g. `src/Database.cpp:86`), `QTextCodec`, `qrand/qsrand`, `QDesktopWidget`,
versioned QML imports (`import QtQuick` unversioned ×24, matching desktop
style), deprecated llama batch API (`llama_batch_get_one`/`llama_decode`
mentioned only in a comment explaining their avoidance,
`src/AiCompanion.cpp:53-54`; current `llama_batch_ext_*`/`llama_process`
used at `:57-92`).

Flagged for slices A/C/D (not all are "deprecated" — labelled honestly):

| Finding | Evidence | Verdict |
|---|---|---|
| Qt **private** API: `QtAndroidPrivate::startActivity` + `<QtCore/private/qandroidextras_p.h>` | `src/AppController.cpp:29,1791` | Private API, no stability guarantee across Qt 6.8.3→6.12.0 — highest-risk item in the Qt bump; slice D/A must re-verify or replace with public `QNativeInterface::QAndroidApplication`/activity-result APIs available in 6.12. |
| Context-property injection `engine.rootContext()->setContextProperty("app", …)` | `src/main.cpp` (engine setup) | Not deprecated, but legacy style vs desktop QML_ELEMENT/singleton registration; changing it risks QML breakage under UI freeze — leave unless A proves equivalence. |
| `QVector<T>` throughout | e.g. `src/AiCompanion.h:111,135-139`, `src/AppController.h:197,202` | Not deprecated in Qt 6 (alias of QList); desktop also uses QVector. No action. |
| `QFileInfo::exists(path)` static, `QDateTime::currentDateTime()` | `src/AiCompanion.cpp:236`, `src/AppController.cpp:433,509`, `src/TorChat.cpp:41` | Current APIs, not deprecated. No action. |
| No `QT_DISABLE_DEPRECATED_UP_TO` / `-Werror=deprecated-declarations` | absent from `CMakeLists.txt` (desktop: `cmake/MoodboostCompiler.cmake:106,113`) | Add desktop gate (slice A) — this is the enforcement mechanism for the user's rule. |
| Old pins as "old libraries": Qt 6.8.3 kit, C++17, llama b13023, vendored Botan 3.9.0 / OpenSSL 3.3.2 / SQLite 3.46.1, tor-android 0.4.9.18.1 | §15.1 evidence | Bump to desktop pins where matched; pin-and-verify where desktop floats (Botan/SQLCipher/OpenSSL). |

## 16. Slice E tests — actual results in this VM (2026-12-26)

| Test | Command | Result |
|---|---|---|
| `tests/test_companion_migration.py` | `python3 tests/test_companion_migration.py -v` | **11/11 pass** (synthetic sqlite3 DBs; reference semantics) |
| `tests/check_ui_hashes.py` | `--tree pristine --manifest ui-hashes-before.txt` | **36/36 identical, 0 failures** |
| `tests/check_interop_constants.py` | `desktop` | **0 failures** (all contract constants + 11 tables/11 indexes/0 triggers) |
| `tests/check_interop_constants.py` | `--before pristine` | 0 failures, **5 expected warnings** (SmolLM2 model size/SHA, missing ChatGuard asset/thresholds) |
| `tests/check_interop_constants.py` | `pristine` (no `--before`) | 5 failures = exactly the before-state gaps above |
| `tests/bench_chatguard.py` | `--tree desktop` | **SKIP exit 2** — no host Qt6Core in this VM (`g++` present, Qt flags not found); core+asset located correctly. Coordinator runs on Qt 6.12 build host. |
| `tests/bench_chatguard.py` | `--tree pristine` | **SKIP exit 2** — no `moderation/core` or asset (expected before slice B) |

No APK, Android device, or desktop app was run in this slice; latency and
APK numbers above are labelled estimates/VM-only where applicable.

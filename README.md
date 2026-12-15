# Moodboost for Android (lightweight C++ + QML port)

A fast, small, offline-first Android port of the desktop Moodboost app
(Qt Widgets, Windows/Linux). Everything essential is re-implemented in a
slim Qt Quick stack:

- **C++ core** (`src/`): one `AppController` facade over a tiny `Database`
  layer (QtSql/SQLite, prepared statements, WAL). Only these Qt modules are
  linked: `Core Gui Quick QuickControls2 Sql Network`.
- **QML UI** (`qml/`): lazy-loaded pages (StackView), Material style,
  custom Canvas chart (no QtCharts), games in pure QML/JS.
- **Bundled offline content** (`data/`): affirmations, gratitude prompts,
  helplines and crisis phrases copied from the desktop app.

## Features

| Area | What you get |
| --- | --- |
| Home | 12-mood check-in with notes, streak/longest/total/open-tasks, daily affirmation, recent entries |
| Journal | Full check-in history with delete |
| Tasks | Priority, due dates, All/Today/Done filters, progress bar |
| Calm | Box (4-4-4-4) & Calm (4-7-8) breathing with animation, gratitude journal with 60 prompts |
| Games | Tic Tac Toe, Memory Match, 2048, Snake — offline, best scores on-device |
| Insights | 7-day mood chart (Canvas), mood distribution, streak milestones (3…365d) |
| Companion | On-device LLM chat (llama.cpp b13023, SmolLM2-1.7B-Instruct Q4_K_M only — the same single supported model as desktop main, SHA-256 verified, ≥3 GB RAM gate) behind the desktop's deterministic safety pipeline (CrisisClassifier + SafetyFilter: crisis/injection/advice/supportive/language-gate fixed texts, buffered output, fail-closed). No model/RAM → templates-only notice; safety paths always work. Includes AI reflection for gratitude entries |
| Tor chat | Anonymous fixed `.onion` IRC room (**#moodboost-community**) over bundled in-process Tor (libtor.so), random nickname, ephemeral messages |
| Library | Mood-matched free books/talks/audio from archive.org (online only, opens in browser) |
| More | Dark mode, optional PIN lock (+ auto-lock in background), JSON export/copy, wipe-all, support |

## Native extras: AI model & Tor (how they fit "lightweight")

- **AI model is not bundled in the APK.** The Companion tab downloads the
  same single supported GGUF model as desktop main (**SmolLM2-1.7B-Instruct
  Q4_K_M**, 1.06 GB, SHA-256 verified; needs ≥3 GB RAM). llama.cpp (same
  pinned tag `b13023` as the desktop app) is compiled in statically and
  runs generation on the CPU with no network (2048 context, 400-token chat
  replies, penalties → top-p 0.9 → temp 0.7 sampling, ChatML prompts).
  Until a model is downloaded, the deterministic safety templates still
  answer safety/advice/language-gate messages and other chat gets the
  templates-only notice; crisis text always gets the fixed safe reply,
  and model output passes the safety filter before display.
- **Tor is bundled as `libtor.so`** (Guardian Project tor-android
  0.4.9.18.1, see `third_party/tor/NOTICE.md`) and runs **in-process**
  (`tor_main` on a thread) because Android forbids executing extracted
  binaries. It starts only when you tap “Start Tor & join”, bootstraps
  circuits, then the IRC client connects over SOCKS5h to the fixed
  `.onion` room. Disconnecting leaves the IRC room; Tor itself stops
  when the app process closes (in-process `tor_main` has no clean stop).
- Still not ported: the Internet Archive in-app media player (Library
  opens items in the browser) and the desktop SQLCipher/Botan vault
  stack (see security model below).

## Privacy & security model (v1)

- No accounts, ads, analytics or tracking. No network use except the
  Library page's archive.org search (and links you tap).
- Data lives in a plain SQLite database inside **Android app-private
  storage** (`allowBackup=false`), readable only by this app on a
  non-rooted device.
- Optional **PIN lock**: salted, 60k-round iterated SHA-256 verifier in
  the DB; locks on start and when backgrounded. This gates the UI — it is
  **not** SQLCipher-grade encryption of the database like the desktop
  vault. Roadmap: optional SQLCipher (arm64) profile if strong at-rest
  encryption is required on Android.

## Build (local, Windows)

Toolchain used here (all portable, under your user profile):

- Qt 6.8.3 for Android `arm64-v8a` (+ desktop host tools) via `aqtinstall`
- Android SDK (platforms;android-35, build-tools;35.0.0, NDK 26.3.11584864)
- JDK 17 (Temurin)
- CMake + Ninja (CLion-bundled copies work)

```powershell
# one-time toolchain setup equivalent to tools/setup-android.ps1 used for this build
.\build-apk.ps1
```

`build-apk.ps1` configures with the Qt Android toolchain
(`android_arm64_v8a` only — smallest APK), builds the
`MoodBoostAndroid_apk` target, and copies the debug-signed APK to
`dist\Moodboost-android-arm64-v8a.apk`.

Package: `io.moodboost.android`, minSdk 28, targetSdk 35, single ABI
(`arm64-v8a`, covers virtually all modern phones).

## Project layout

```text
Moodboost-Android/
├── CMakeLists.txt
├── build-apk.ps1            # local one-command APK build
├── android/
│   └── AndroidManifest.xml  # QtActivity, INTERNET, no backup
├── data/                    # affirmations, gratitude prompts, helplines, crisis phrases
├── qml/                     # Main + pages + Theme/Card/PageHeader + 4 games
└── src/
    ├── main.cpp             # QGuiApplication + QML engine (Material style)
    ├── AppController.*      # QML-facing facade (properties + invokables)
    └── Database.*           # SQLite schema + repositories (moods/tasks/gratitude/chat/settings)
```

## License

GPL-3.0-or-later, same as the desktop app. See `LICENSE`.
Bundled content is ported from Moodboost desktop (same license).
Supports: findahelpline.com (see Support page).

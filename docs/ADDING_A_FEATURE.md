# Adding a feature (Android)

Moodboost Android ships **one** native library. Every feature is a static
module that dead-strips into it. Structure serves cheap devices: APK size,
cold startup, RAM, battery, storage — in that order when they conflict
with desktop-style tidiness.

## Layers (dependencies point down only)

| Layer | Module | Owns | May link |
|---|---|---|---|
| 1 | `mb_vault` (`src/vault/core/*`), `mb_data` (`src/data/repositories/*`) | JWE vault (`moodboost.jwe`), repositories over the in-memory JSON store | QtCore, cjose + OpenSSL (vault only) |
| 2 | `mb_safety`, `chatguard_moderation` (`moderation/`) | Safety pipeline, ChatGuard Stage 1 | QtCore |
| 3 | `mb_tor`, `mb_companion`, `companion_core` (`ai_companion/`) | Tor chat, AI companion | layers ≤3, QtCore/Network, llama (companion only) |
| 4 | `mb_app` (`src/AppController.*`) | QML-facing `app` bridge | layers ≤4, QtCore/Gui/Network |
| 5 | `MoodboostAndroid` (`src/main.cpp`) | Entry point, QML module, resources | everything below |
| 6 | `qml/` | UI pages (**byte-identical; do not edit for backend work**) | `app` context property only |

`tools/check_architecture.py` enforces this, the Qt 6.12.0 exact pin,
C++23, dependency ownership (llama → companion, cjose/OpenSSL → vault),
the lean Qt surface, and logging rules. Run it before committing; CI runs
it on every push/PR.

## Adding code

1. **Pick the layer first.** Pure logic (no QML, ideally QtCore-only) goes
   in the lowest layer that fits — that is what makes it host-testable.
2. **Add files to the owning module's `SOURCES`** in the root
   `CMakeLists.txt` (`mb_add_feature_module(...)`), or to
   `moderation/`/`ai_companion/` if it belongs there. Register new flat
   `src/` stems in `SRC_MODULES` in `tools/check_architecture.py`.
   Do not create a new top-level target or a new `.so`.
3. **Link minimally.** `PUBLIC_LIBRARIES` only when your public headers
   include the dependency's headers; otherwise `PRIVATE_LIBRARIES`.
   Request only the Qt components you use. The allowed Qt surface is
   Core/Gui/Quick/QuickControls2/Network (+Test on host). Widgets,
   Multimedia, Svg, Charts, Concurrent, etc. fail the architecture check:
   each ships extra libraries/plugins in the APK and loads at startup.
   If a feature truly needs one, that is a deliberate, measured decision
   (APK delta + cold-start delta on a cheap device), not a drive-by.
4. **No deprecated APIs.** Qt is pinned **6.12.0 exactly** (desktop
   parity — not 6.12.1+), `QT_DISABLE_DEPRECATED_UP_TO=0x060C00`, and
   deprecation warnings are errors on first-party targets. Never add
   `-Wno-deprecated` or `QT_DISABLE_DEPRECATED_*_WARNINGS`; fix the call
   site. C++23, Clang + lld only (configure fails otherwise).
5. **QML:** do not edit existing `.qml` files for backend features.
   Preserve every existing QML-facing API (properties, invokables,
   signals) exactly; add new API only. `qmllint --max-warnings 0` must
   pass in CI.
6. **Resources:** add JSON to the `bundled_data` `qt_add_resources` call
   (compressed, `--threshold 10`). Large assets get their own split
   resource (like the ChatGuard asset in `moderation/`), never a second
   copy. Already-compressed files (PNG) stay as-is.
7. **Tests:** host core tests only (`MOODBOOST_BUILD_TESTS`, preset
   `linux-host-tests`). Tests never build into the APK. Logic that needs
   Android/JNI/vendored arm64 libs belongs behind a QtCore-level seam so
   the logic itself is testable on the host.

## Android optimization rules

- **Lazy by default.** Nothing heavy at startup: no eager Tor bootstrap,
  no model load, no audio/engine init, no network. Construct bridges
  cheaply; start work on first use (first page open / explicit action).
  Cold start on a cheap device is the budget everything else spends.
- **RAM:** stream/chunk large data; cap in-memory history; free model /
  Tor resources when the feature closes or the app backgrounds.
- **Battery:** no polling loops, no wakelocks, no background threads
  idling. Timers only while the relevant page is visible.
- **Storage:** models and caches are user-visible downloads with explicit
  delete; never bundle model weights in the APK.
- **Size:** static + PIC + sections + `--gc-sections`/`--icf=safe` +
  hidden visibility + Release strip are already configured. Don't defeat
  them (no `WHOLE_ARCHIVE`, no exported symbols, no unity/LTO on
  third-party, no new `.so`).
- **ABI:** arm64-v8a only until vendored deps exist for another ABI;
  packaging is split-per-ABI ready (`aab` target).

## Pins

Shared libraries follow the **desktop tree exactly** (Qt 6.12.0,
llama.cpp v1.2.0 + `cmake/patch_llama_v120.cmake`). Android-only tooling
is latest-stable exact-pinned in CI/`build-apk.ps1` (NDK r30, JDK 21,
CMake 4.5.2, Ninja 1.13.2, SDK 37/build-tools 37.0.0; Gradle/AGP ship
with Qt). Vendored artifact pins and known mismatches live in
`cmake/MoodboostDependencies.cmake` — configure warns on mismatch;
`MOODBOOST_STRICT_DEP_PINS=ON` makes it fatal once artifacts match.

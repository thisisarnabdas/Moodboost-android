# ChatGuard Integration Instructions (for AI coding agents and humans)

You are integrating or updating ChatGuard inside a Moodboost host project
(desktop or Android). Execute these instructions exactly. This file is
self-contained; you do not need any prior conversation.

## Purpose

ChatGuard is a canonical, pluggable moderation module. One tree serves both
Moodboost desktop and Moodboost Android. Improvements are made in the
canonical ChatGuard tree and synced into each host's `moderation/` folder.
Hosts never carry forked ChatGuard edits.

## Invariants: never break these

1. **Host code is untouched.** Only the host's `moderation/` directory is
   replaced/updated. Never edit host CMake, QML, C++, or tests to make
   ChatGuard fit. If it does not fit, STOP and report (see Failure handling).
2. **No per-host forks.** A fix needed by one host goes into canonical
   ChatGuard, then re-syncs to both hosts.
3. **Compatibility surface is frozen** (see below). Renaming any of it is a
   breaking change requiring a major version bump and host coordination.
4. **Model asset is pinned.** `assets/chatguard_stage1.bin` SHA-256 must
   match `CHATGUARD_MODEL_SHA256` in `core/ChatGuardVersion.h`.

## Compatibility surface (what hosts depend on)

- Directory: host `moderation/` via `add_subdirectory(moderation)`.
- Targets: `chatguard_moderation` (STATIC), alias `Moodboost::ChatGuard`
  (also `ChatGuard::ChatGuard`), `chatguard_resources` (OBJECT),
  `chatguard_qml` (INTERFACE, desktop only), alias
  `Moodboost::ChatGuardQml`, test target/test name `tst_moderation`.
- Include root is `moderation/` itself: hosts include `"core/ModerationEngine.h"`,
  `"qml/ChatModerator.h"` (desktop), etc.
- CMake variables set in parent scope (desktop): `CHATGUARD_QML_SOURCES`,
  `CHATGUARD_QML_FILES`.
- Resource path: `:/moderation/chatguard_stage1.bin`.
- Namespace: `moodboost::chatguard`. QML type: `ChatModerator`
  (compiled into the host QML module on desktop), file
  `qml/ModerationBanner.qml`.
- Options: `CHATGUARD_BUILD_TESTS` (defaults to host `MOODBOOST_BUILD_TESTS`,
  else `BUILD_TESTING`, else ON), `CHATGUARD_BUILD_QML_ADAPTER` (auto: ON
  desktop/standalone, OFF Android). Public compile definition:
  `CHATGUARD_VERSION="x.y"`. There is no Stage 2: it has been removed.
  A host CMake cache variable named `CHATGUARD_ENABLE_STAGE2` is simply
  ignored; hosts do not need to remove it.
- Model: CGM v2, per-language nudge/block thresholds stored in the model
  header (English 0.35/0.65, Bangla 0.50/0.80, Banglish 0.50/0.85),
  first-person distress downgraded Block -> Nudge (`distress_protection`,
  never lock). Hosts need no threshold code.
- Qt 6.12.x for desktop and standalone builds (6.12.0 pinned exactly on
  Android), C++23. Android build is core-only: Qt Core only, no QML adapter,
  hidden visibility/PIC/function sections for dead-strip. This is automatic
  via the `ANDROID` CMake variable; hosts set nothing.

## Inputs you need

- Canonical ChatGuard tree (this directory).
- Host project root containing (or to contain) `moderation/`.
- Python 3 for the sync script (stdlib only, Windows/macOS/Linux).

## Exact steps: both projects

1. Verify the model pin before syncing:
   ```sh
   sha256sum assets/chatguard_stage1.bin
   grep CHATGUARD_MODEL_SHA256 core/ChatGuardVersion.h
   ```
   Expected: identical hash
   `b841ec71cc9f7eee6ec0c97685c85293bb0671a023ff4110c24683b3e4a9cfd4`
   for version 1.0 (future versions: hash in the header wins).
   On Windows use `Get-FileHash assets\chatguard_stage1.bin`.
2. Dry-run the sync and read the full report:
   ```sh
   python3 scripts/sync_to_project.py --project /path/to/host --dry-run
   ```
   Expected output: counts `added/updated/unchanged/host-modified/removed`
   and one line per file. `HOST-MODIFIED` lines mean the host copy diverged
   from the last sync manifest (or this is a first sync over a forked copy).
3. If host-modified files exist: inspect each diff. Port any real fix back
   into canonical ChatGuard first, bump version, then sync. Only then use
   `--force`. Never silently overwrite host modifications.
4. First sync over an older `moderation/` copy: stale files that are
   not in canonical and not in any manifest (e.g. old Stage 2 sources)
   are NOT auto-deleted. After sync, delete leftover files under
   `moderation/` that the dry-run did not list as synced, then rebuild.
   This is still inside `moderation/` only.
5. Sync:
   ```sh
   python3 scripts/sync_to_project.py --project /path/to/host [--force]
   ```
   Expected final line: `synced ChatGuard <version> -> <host>/moderation (N files)`.
   Profile is auto-detected (`android` if the host has
   `android/AndroidManifest.xml`, else `desktop`; override `--profile`).
   Android profile excludes `qml/` (core-only).
   A `.chatguard-manifest.json` is written into `moderation/` recording the
   version and per-file SHA-256. Commit it with the host.
6. Prove host code untouched:
   ```sh
   git -C /path/to/host status --porcelain
   ```
   Expected: changes only under `moderation/`. Any change outside it is a
   failure. Revert it and report.
7. Build and test (below). Do not skip verification.

## Verification: desktop

Use the host's normal preset/toolchain (Qt 6.12.x, Clang+lld, C++23).
Generic form:
```sh
cmake -S /path/to/host -B /path/to/host/build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=<Qt 6.12.0 path>
cmake --build /path/to/host/build
ctest --test-dir /path/to/host/build -R tst_moderation --output-on-failure
```
Expected: build links, `tst_moderation` passes. Then run the host's full
test suite (excluding only tests the host owner has explicitly skipped)
and architecture checker if present (`python3 tools/check_architecture.py`).
Expected: pass, no new warnings from `moderation/`.

## Verification: Android

1. Host tests first (same ctest command on a host build if the project
   supports it; `tst_moderation` must pass).
2. Build the APK with the project's own script/CI
   (e.g. `build-apk.xsh` / Gradle `assembleRelease`).
   Expected: BUILD SUCCESSFUL, APK contains no llama/SQLCipher/Botan libs,
   native libs 16 KB aligned, `:/moderation/chatguard_stage1.bin` embedded
   via `chatguard_resources`.
3. Confirm Android stayed core-only: configure log/targets must not require
   Qt Qml/Quick for `chatguard_moderation`.

## Standalone verification (canonical tree itself)

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=<Qt 6.12.x path>
cmake --build build
ctest --test-dir build --output-on-failure
```
Expected: `tst_moderation` passes.

## Update workflow (future ChatGuard improvements)

1. Make the improvement in canonical ChatGuard only. Never edit a host's
   `moderation/` copy directly.
2. If the model changes: update `assets/chatguard_stage1.bin`,
   `CHATGUARD_MODEL_SHA256`/`CHATGUARD_MODEL_SIZE_BYTES` in
   `core/ChatGuardVersion.h`, and the CMake `CHATGUARD_MODEL_SHA256`.
   Model size and hash syncs are automatic: the Android host's
   `tests/check_interop_constants.py` reads the expected size and hash from
   `moderation/core/ChatGuardVersion.h`. A deliberate policy-threshold change
   requires updating the expected threshold table in Moodboost-android
   `tests/check_interop_constants.py`; the model header check there will not
   absorb a policy change by itself.
3. Versions increment automatically per release (1.0, 1.1, ..., 1.9, 2.0,
   ...): the release workflow computes the next version from tags and passes
   `CHATGUARD_VERSION` to CMake. Update the header/CMake defaults only when
   the source snapshot itself needs a fixed stamp.
4. Run standalone verification. Then sync to desktop, verify, sync to
   Android, verify. Both hosts should report the same version in their
   `.chatguard-manifest.json`.
5. Commit canonical first, then each host's `moderation/` sync as its own
   commit mentioning the ChatGuard version.

## Failure handling

- Sync refuses (host-modified files): stop, inspect, port fixes to
  canonical, retry with `--force` only after that.
- Build/test failure after sync: do NOT edit host code to force a fit.
  Capture the first error, check whether canonical standalone passes, and
  report: host, ChatGuard version, command, first error lines, and whether
  `git status` shows changes outside `moderation/` (it must not).
- Model hash mismatch: stop. Do not sync a model that does not match the
  pinned hash in the version header.
- Qt version mismatch: ChatGuard supports Qt 6.12.x for desktop and
  standalone builds, and Android pins 6.12.0 exactly. Report; do not relax a
  host's pin inside a host copy.

## Rollback

In the host repo: `git checkout -- moderation/` (or revert the sync commit),
delete `moderation/.chatguard-manifest.json` if it was newly added, rebuild,
rerun `tst_moderation`. Rollback never touches host code because sync never
did.

## What sync copies / does not copy

Copied into `moderation/`: CMakeLists.txt, INTEGRATION.md, README.md,
LICENSE, COPYRIGHT, THIRD_PARTY_NOTICES.md, `core/`, `qml/`, `tests/`,
`python/`, `resources/`, `scripts/`, `assets/chatguard_stage1.bin`.
Not copied: `report/`, `assets/stats/`, `eval/` (presentation and
held-out evaluation material, canonical repo only). Files removed from canonical are removed from `moderation/` on
sync (listed as REMOVE in dry-run) only if they were in the prior manifest.

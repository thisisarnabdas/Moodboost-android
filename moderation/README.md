# ChatGuard

ChatGuard is a small offline moderation engine for short chat messages in
English, Bengali script, and Banglish. It decides whether a message should be
allowed, nudged, or blocked, with no network calls and no runtime list of
banned words. It runs in Moodboost Anonymous Tor Chat and builds as a standalone
C++ library (Qt 6.12.0, C++23).

## Key facts

| Item | Value |
| :--- | :--- |
| Model | `assets/chatguard_stage1.bin`, 1,280,072 bytes, CGM v2 |
| SHA-256 | `b841ec71cc9f7eee6ec0c97685c85293bb0671a023ff4110c24683b3e4a9cfd4` |
| Checksum | FNV-1a `0xcd340d2b0ef49e61` |
| Features | 80,000 hashed word (1-2 gram) and character (3-6 gram) features |
| Thresholds (nudge/block) | English 0.35/0.65, Bangla 0.50/0.80, Banglish 0.50/0.85 |
| Held-out set | 3,192 rows; block recall 0.863, block FPR 0.049, contact guard 60/60 |

## How it works

1. **ContactInfoGuard** catches links, phone numbers, and e-mail addresses
   first, returning `Block` with `contact_link`, `contact_phone`, or
   `contact_email`. Moodboost shows a notice and never locks.
2. **Normalizer** unifies Unicode, strips hidden characters, folds Bengali
   digits, replaces contact details with placeholders, and collapses whitespace.
3. **FastRules** handles empty text (`empty`), floods (`spam`), and an optional
   local blocklist (`blocklist`).
4. **Stage1LinearModel** scores the text from 0 to 1 with 80,000 hashed word
   and character features.
5. **Conditional views** rescore evasion tricks and Banglish spelling variants
   only when the score is at least 0.25 or markers appear; the highest score
   wins.
6. **Policy** applies the language's thresholds from the model header: `Allow`
   below nudge, `Nudge` between, `Block` at or above block. First-person
   distress lowers `Block` to `Nudge` (`distress_protection`) and never locks.

The scoring core needs only Qt 6 Core. The QML adapter in `qml/` runs scoring on
a worker thread. Rules live in `core/ModerationEngine.cpp` and mirror in
`python/policy.py`.

## Build and test

Needs Qt 6.12.x (`Core`, `Qml`, `Quick`, `Test`; 6.12.0 pinned on Android),
CMake 3.21+, C++23, and Ninja.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

## Use from C++

```cpp
#include "core/ModerationEngine.h"
moodboost::chatguard::ModerationEngineOptions options;
options.useDefaultBlocklist = false;
auto engine = moodboost::chatguard::ModerationEngine::loadFromFile(
    "assets/chatguard_stage1.bin", options);
auto result = engine->moderate("hello, how are you?"); // Allow / Nudge / Block
```

`loadFromBytes`, `reloadBlocklist(path)`, and `releaseScratch()` are also
available.

## Model

`assets/chatguard_stage1.bin` is a little-endian CGM v2 file: a 64-byte header
(version 2, 80,000 features, bias `1.58289719`, gray-zone gate `0.25`, scales,
three threshold pairs), 80,000 16-byte records (FNV-1a hash, float32 IDF,
float32 weight), and an 8-byte FNV-1a checksum. The loader validates structure,
parameter ranges, feature order, and checksum. IDF values span 2.768 to 11.368
(mean 9.200); weights span -9.764 to 5.963 (mean -0.0082), with 40,696 positive
and 39,304 negative weights. The SHA-256 pin is in `core/ChatGuardVersion.h`.

The model is embedded as `:/moderation/chatguard_stage1.bin`, taking 953,985
bytes with zstd `rcc --threshold 10` or 1,026,868 bytes with zlib (25.5% or
19.8% smaller than raw).

## Training and evaluation

Install `python/requirements.txt`, then run:

```sh
python python/prepare_external_datasets.py --raw-dir ~/.cache/moodboost-chatguard --output ~/.cache/moodboost-chatguard/external_corpus.jsonl
python python/retrain.py --corpus resources/ai/chat_moderation.json --external-corpus ~/.cache/moodboost-chatguard/external_corpus.jsonl --extra-weight 4.2 --out assets/chatguard_stage1.bin
python python/export_golden_tests.py
python3 eval/run_eval.py
```

Training uses the 656-phrase seed corpus, transfer examples, generated
additions, and three external CC BY 4.0 corpora (attribution in
`THIRD_PARTY_NOTICES.md`). Rows matching the frozen held-out set
`eval/heldout.jsonl` are dropped; never train on it.
`python python/train_stage1.py` is a synthetic-only baseline. There is no
Stage 2 model; the engine is Stage 1 only.

## Tests

`tst_moderation` covers normalization parity (34), Stage 1 golden scores (39),
loader rejection, fast rules, blocklist, budgets, thresholds and distress
protection, evasion/adversarial cases (80), Banglish folding, and contact-info
cases (70). Three benign `known_fail` cases land in the Nudge band:
`gr8 job, see u l8r` (~0.51), `lets kill some time together` (~0.53), and
`a b c d e f g, now i know my abc` (~0.64).

## Sync and license

Moodboost desktop and Android include this tree as `moderation/` and never edit
it. Sync with `python3 scripts/sync_to_project.py --project /path/to/host`; the
script writes `.chatguard-manifest.json` with per-file SHA-256 and skips `qml/`
for Android. Version and model pin live in `core/ChatGuardVersion.h`. Model
size/hash changes sync automatically in the Android interop test;
policy-threshold changes also need the expected threshold table updated in
Moodboost-android `tests/check_interop_constants.py`. See `INTEGRATION.md`.

Copyright (C) 2026 Arnab Das. GPL-3.0-or-later; see `LICENSE` and `COPYRIGHT`.

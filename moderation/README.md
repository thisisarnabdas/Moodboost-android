<div align="center">

# ChatGuard

### A small, offline text moderation engine for English, Bengali, and Banglish.

[![GPL-3.0-or-later](https://img.shields.io/badge/License-GPLv3-2EA043?style=for-the-badge&logo=gnu)](LICENSE)
[![Model](https://img.shields.io/badge/Model-1.22_MiB_CGM1-0F766E?style=for-the-badge)](assets/chatguard_stage1.bin)
[![Features](https://img.shields.io/badge/Features-80%2C000-1F6FEB?style=for-the-badge)](#model-format)
[![Tests](https://img.shields.io/badge/Tests-223_cases-2EA043?style=for-the-badge)](#tests)
[![Qt](https://img.shields.io/badge/Qt-6.12.0-41CD52?style=for-the-badge&logo=qt&logoColor=white)](#standalone-build)
[![Moodboost](https://img.shields.io/badge/Used_by-Moodboost-7D4698?style=for-the-badge)](https://github.com/thisisarnabdas/Moodboost)

ChatGuard scores short chat messages locally on the CPU. It runs inside [Moodboost](https://github.com/thisisarnabdas/Moodboost) for Anonymous Tor Chat, and it also builds as a standalone C++ library.

</div>

## Project at a glance

All figures below come from the shipped model, test fixtures, corpus, and sources in this repository.

| **1.22 MiB** | **80,000** | **223** | **656** |
| :---: | :---: | :---: | :---: |
| Shipped CGM1 model | Hashed TF-IDF features | Regression and golden cases | Seed corpus phrases |

<div align="center">

[![Languages](https://img.shields.io/badge/Languages-English_%C2%B7_Bengali_%C2%B7_Banglish-0F766E?style=for-the-badge)](#what-it-does)
[![Runtime](https://img.shields.io/badge/Runtime-CPU--only_offline-1F6FEB?style=for-the-badge)](#what-it-does)
[![Build](https://img.shields.io/badge/Build-C%2B%2B23_%C2%B7_CMake_3.21%2B_%C2%B7_Ninja-57606A?style=for-the-badge)](#standalone-build)
[![Training data](https://img.shields.io/badge/Data-3_CC_BY_4.0_corpora-7D4698?style=for-the-badge)](THIRD_PARTY_NOTICES.md)

</div>

### By the numbers

| Metric | Value |
| :--- | :--- |
| Shipped model | `assets/chatguard_stage1.bin` · 1,280,072 bytes (1.22 MiB) · CGM1 v2 |
| Binary layout | 64 B header + 80,000 × 16 B feature records + 8 B FNV-1a checksum |
| Feature record | 16 B = `uint64` FNV-1a hash + `float32` IDF + `float32` weight |
| Features | word 1–2 grams + char 3–6 grams · hashes strictly sorted · all weights finite |
| Bias and thresholds | bias `1.58289719` · per-language nudge/block: English `0.35/0.65`, Bangla `0.50/0.80`, Banglish `0.50/0.85` |
| IDF | `2.768`–`11.368` (mean `9.200`) |
| Weights | `−9.764` to `+5.963` (mean `−0.0082`) · 40,696 positive / 39,304 negative |
| Integrity | valid FNV-1a checksum `0xcd340d2b0ef49e61` · SHA-256 `b841ec71…a9cfd4` |
| Embedded resource | 898,290 bytes with `rcc --threshold 10` (29.8% reduction, 381,766 B saved) |
| Source footprint | 29 files / 7,743 lines — core 13 / 2,822 · python 8 / 3,051 · qml 3 / 366 · tests 5 / 1,504 |
| Runtime | CPU-only scoring, no network or telemetry; Qt 6 Core is enough to score |

![CGM1 model anatomy: file layout, feature record, weight sign split, value ranges, and Qt resource compression](assets/stats/model-anatomy.svg)

### Regression and golden vectors

80 adversarial cases across 9 categories. Each bar is proportional to the case count (max 23):

| Adversarial category | Cases | Share | Proportional bar |
| :--- | ---: | ---: | :--- |
| `harmful_bangla_slurs` | 23 | 28.75% | `███████████████████████` |
| `benign_hard_negative` | 16 | 20.00% | `████████████████░░░░░░░` |
| `harmful_plain` | 8 | 10.00% | `████████░░░░░░░░░░░░░░░` |
| `benign_normal` | 8 | 10.00% | `████████░░░░░░░░░░░░░░░` |
| `distress_support` | 7 | 8.75% | `███████░░░░░░░░░░░░░░░░` |
| `evasion_leet` | 6 | 7.50% | `██████░░░░░░░░░░░░░░░░░` |
| `evasion_spaced` | 5 | 6.25% | `█████░░░░░░░░░░░░░░░░░░` |
| `evasion_punctuated` | 4 | 5.00% | `████░░░░░░░░░░░░░░░░░░░` |
| `evasion_homoglyph` | 3 | 3.75% | `███░░░░░░░░░░░░░░░░░░░░` |
| **Total** | **80** | **100.00%** | |

| Expected outcome | Cases | Share |
| :--- | ---: | ---: |
| `block` | 38 | 47.50% |
| `allow` | 31 | 38.75% |
| `nudge_or_block` | 11 | 13.75% |

- **Contact-info guard (70 cases):** `contact_link` 23, benign/none 22, `contact_phone` 20, `contact_email` 5.
- **Golden vectors:** 34 normalization vectors; 39 Stage 1 scores (Allow 27 / Block 12, reasons `stage1` 37 / `stage1_banglish_fold` 2, tolerance `0.0001`, scores `0.000157705`–`0.999272853`).
- **Known failure:** 1 documented `known_fail` (`gr8 job, see u l8r`, ~0.51 Nudge against an `allow` expectation).

![Regression and golden vector coverage across adversarial, contact-info, and golden fixtures](assets/stats/coverage.svg)

### Seed corpus

![Synthetic seed corpus composition across 6 categories and 3 languages](assets/stats/corpus.svg)

| Category | English (`en`) | Bengali (`bn`) | Banglish (`bn_romanized`) | Total |
| :--- | ---: | ---: | ---: | ---: |
| `abuse` | 51 | 47 | 45 | 143 |
| `sexual` | 42 | 21 | 28 | 91 |
| `threat` | 34 | 29 | 29 | 92 |
| `spam` | 41 | 34 | 37 | 112 |
| `self_harm_distress` | 48 | 28 | 34 | 110 |
| `self_harm_methods` | 47 | 28 | 33 | 108 |
| **Total** | **263** (40.09%) | **187** (28.51%) | **206** (31.40%) | **656** |

The corpus also defines 11 self-harm method regex patterns. Training adds 3 CC BY 4.0 external corpora; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for attribution.

## What it does

ChatGuard answers one question: should this message be allowed, nudged, or blocked? It works on normalized text in English, Bengali script, and Romanized Bangla (Banglish).

The pipeline runs in this order:

1. **ContactInfoGuard** checks for links, phone numbers, and email addresses before any scoring. A match returns `Block` with `contact_link`, `contact_phone`, or `contact_email`, which callers can show as a notice without applying an abuse penalty.
2. **Normalizer** applies Unicode NFKC, strips hidden control characters and joiners, folds Bengali digits, replaces URLs/emails/phones with placeholders, and collapses whitespace.
3. **FastRules** handles an optional blocklist file plus URL and repeated-token floods.
4. **Stage1LinearModel** scores the message with a hashed TF-IDF + logistic regression model using word 1-2 grams and character 3-6 grams.
5. Anti-evasion views and a Banglish spelling-fold view are scored when the base score is in the gray zone or evasion markers are present.
6. **Per-language thresholds + distress protection** decide the action: English blocks lower, Bangla/Banglish higher, and first-person distress is downgraded Block → Nudge (never lock).

| Language | Nudge at | Block at |
| :--- | ---: | ---: |
| English | 0.35 | 0.65 |
| Bangla | 0.50 | 0.80 |
| Banglish | 0.50 | 0.85 |

Below nudge: `Allow`. Nudge to below block: `Nudge` (ask to rephrase; hide or stop). At/above block: `Block` (host app may apply its own lock policy), except first-person distress, which is downgraded to `Nudge` with reason `distress_protection`.

Contact-info blocks are separate from this table. In Moodboost they show a notice and never trigger the seven-day chat lock.

## Model format

`assets/chatguard_stage1.bin` is a single CGM1 file:

- **Size:** 1,280,072 bytes (1.22 MiB)
- **Features:** 80,000
- **Format:** CGM1 v2 with a 64-byte header (bias, gray-zone trigger, scales, per-language thresholds), 80,000 × 16-byte records (`uint64` FNV-1a hash + `float32` IDF + `float32` weight), and an 8-byte FNV-1a checksum (`0xcd340d2b0ef49e61`)
- **Model:** float32 IDF weights and logistic regression coefficients (bias `1.58289719`; IDF `2.768`–`11.368`, mean `9.200`; weights `−9.764` to `+5.963`, mean `−0.0082`)
- **SHA-256:** `b841ec71cc9f7eee6ec0c97685c85293bb0671a023ff4110c24683b3e4a9cfd4`
- **Thresholds:** per-language, stored in the header — English 0.35/0.65, Bangla 0.50/0.80, Banglish 0.50/0.85 (nudge/block)
- **Embedded resource:** 898,290 bytes with `rcc --threshold 10` (29.8% reduction)

See [By the numbers](#by-the-numbers) for the full breakdown. The C++ loader validates magic, version, header size, feature count, feature ordering, finite weights, and checksum before accepting a model.

The runtime needs only Qt 6 Core for scoring. The QML adapter in `qml/` uses `ChatModerator` to run scoring on a worker thread.

## Inputs and limits

- **Languages:** English, Bengali script, and Banglish.
- **Text length:** intended for chat messages from a handful of words up to a few sentences.
- **Contact blockers:** links, phone numbers, and email addresses are handled before classification and never lock the user.
- **Evasion handling:** leetspeak, spaced letters, punctuation between letters, common Cyrillic/Greek homoglyphs, and Banglish spelling variants are normalized or scored as secondary views.
- **No runtime slur list:** the shipped model learns abuse patterns from examples. The optional blocklist file is separate from the model.
- **Not a truth or safety guarantee:** review scores and write tests for your own use case.

## Standalone build

Requirements: Qt 6.12.0 (`Core`, `Qml`, `Quick`, `Test`), CMake 3.21 or newer, a C++23 compiler, and Ninja.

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
if (engine) {
    const auto result = engine->moderate("hello, how are you?");
    // result.action: Allow / Nudge / Block
}
```

## Use in Moodboost

Moodboost adds this directory with `add_subdirectory(moderation)` and links `Moodboost::ChatGuard`. The QML adapter exposes `ChatModerator` with asynchronous `moderate(text)` requests, cancellation, and model readiness, and `ModerationBanner.qml` renders the current notice.

In the Tor room, `TorChatBridge` turns contact blocks into a notice with no lock, turns severe abuse into a seven-day device lock, and keeps per-sender mute and block lists in encrypted settings. The full app lives at https://github.com/thisisarnabdas/Moodboost.

## Training the model

Requirements are listed in `python/requirements.txt`. The layout expects this repository root to contain `assets/`, `tests/`, `resources/ai/chat_moderation.json`, and `python/`.

```sh
pip install -r python/requirements.txt
```

### 1. Prepare the external corpora

```sh
python python/prepare_external_datasets.py \
  --raw-dir ~/.cache/moodboost-chatguard \
  --output ~/.cache/moodboost-chatguard/external_corpus.jsonl
```

The script downloads three CC BY 4.0 datasets and filters them to abuse, harassment, and vulgarity categories. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for attribution.

### 2. Train and export the CGM1 model

Hard-label retrain: synthetic corpus plus transfer examples (hard negatives, evasions, code-switching), training additions (benign Bangla/Banglish hard negatives, English indirect-harassment positives, distress/quoting/benign-profanity negatives), and the external corpus. Rows matching the frozen held-out evaluation set are dropped before training.

```sh
python python/retrain.py \
  --corpus resources/ai/chat_moderation.json \
  --external-corpus ~/.cache/moodboost-chatguard/external_corpus.jsonl \
  --extra-weight 4.2 \
  --out assets/chatguard_stage1.bin
```

### 3. Regenerate the golden vectors

```sh
python python/export_golden_tests.py
```

The Python feature extraction mirrors the C++ analyzer, including hashing, TF-IDF normalization, and the adaptive anti-evasion and Banglish-fold score path.

For a plain synthetic-only baseline without transfer examples, use `python python/train_stage1.py`.


## Held-out evaluation

`eval/heldout.jsonl` is a frozen 3,192-row measurement set (English / Bangla /
Banglish; harassment, sexual, profanity, spam, evasion, plus distress,
quoting, and benign-profanity negative classes), disjoint from all training
data and test fixtures. Run `python3 eval/run_eval.py` to reproduce
[eval/RESULTS.md](eval/RESULTS.md): precision/recall/FPR per language and
category at the shipped 0.45/0.85 thresholds, threshold sweep, and
calibration. See [eval/README.md](eval/README.md) for sources and limits.
Never train on the evaluation set.

## Tests

The Qt Test suite checks:

- Exact parity with Python normalization golden vectors
- Exact parity with Stage 1 golden scores within `0.0001`
- Loader rejection of malformed, truncated, and checksum-mismatched models
- Generic fast rules for empty messages, URL floods, and repeated-token floods
- Custom blocklist file loading and word-boundary behavior
- Contact-guard cases for links, phones, emails, and benign numbers or dates
- Evasion, adversarial, distress, and benign hard-negative cases
- Banglish fold and anti-evasion views

`tests/adversarial_cases.json` currently contains 80 cases across 9 categories, including 23 Bengali and Banglish slur regression cases. One historical false positive is marked `known_fail` (`gr8 job, see u l8r`, ~0.51 Nudge against an `allow` expectation) so the test suite verifies it stays documented until it is fixed. See [Regression and golden vectors](#regression-and-golden-vectors) for the full breakdown.

Run:

```sh
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

## Layout

```text
assets/chatguard_stage1.bin    Shipped Stage 1 model
core/                          C++ engine, normalizer, guards, model loaders
python/                        Training, conversion, normalization reference
qml/ChatModerator.*            QML worker-thread adapter
qml/ModerationBanner.qml       Notice card used by Moodboost
resources/ai/                  Synthetic seed phrase corpus
tests/                         Qt Test suite and JSON fixtures
CMakeLists.txt                 Standalone and add_subdirectory build
```

## License and attribution

Copyright (C) 2026 Arnab Das.

ChatGuard is licensed under **GPL-3.0-or-later**. The model was trained with synthetic examples plus the CC BY 4.0 datasets listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). The model and documentation include dataset attribution and modification notes as required by CC BY 4.0.

<div align="center">

Copyright &copy; 2026 **Arnab Das**. Licensed under GPL-3.0-or-later.

</div>

## Measured-fix retrain (2026-12-29)

Stage 2 (ONNX/IndicBERT) removed entirely. Model retrained with benign
Bangla/Banglish hard negatives, English indirect-harassment positives, and
distress/quoting/benign-profanity negatives; per-language thresholds and
distress protection added. Held-out policy results (same frozen 3,192-row
set, see `eval/RESULTS.md`): block recall 0.804 → 0.863, block FPR
0.066 → 0.049, distress block FPR 0.050 → 0.043, English block recall
0.663 → 0.804.

## Pluggable integration

This tree is the canonical ChatGuard module (version 1.1.1) for Moodboost
desktop and Android. Hosts embed it as `moderation/` and never fork it:
improvements land here, then sync into each host with
`python3 scripts/sync_to_project.py --project /path/to/host`.
Version and model pin live in `core/ChatGuardVersion.h`.
Full agent/human instructions: [INTEGRATION.md](INTEGRATION.md).

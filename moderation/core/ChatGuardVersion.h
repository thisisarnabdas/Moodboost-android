// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Canonical ChatGuard version stamp. These defaults match the source
// snapshot; CMake release builds override them from the tag-derived
// CHATGUARD_VERSION cache variable. Hosts may static_assert or log these
// without including engine headers.
// The model stamp identifies the shipped Stage 1 asset exactly (CGM v2,
// per-language thresholds, distress protection; Stage 2 removed).
#ifndef CHATGUARD_VERSION_MAJOR
#define CHATGUARD_VERSION_MAJOR 1
#endif
#ifndef CHATGUARD_VERSION_MINOR
#define CHATGUARD_VERSION_MINOR 0
#endif
#ifndef CHATGUARD_VERSION_PATCH
#define CHATGUARD_VERSION_PATCH 0
#endif
#ifndef CHATGUARD_VERSION
#define CHATGUARD_VERSION "1.0"
#endif
#define CHATGUARD_MODEL_SHA256 \
    "b841ec71cc9f7eee6ec0c97685c85293bb0671a023ff4110c24683b3e4a9cfd4"
#define CHATGUARD_MODEL_SIZE_BYTES 1280072

namespace moodboost::chatguard {

inline constexpr const char* kChatGuardVersion = CHATGUARD_VERSION;
inline constexpr const char* kChatGuardModelSha256 = CHATGUARD_MODEL_SHA256;
inline constexpr long long kChatGuardModelSizeBytes = CHATGUARD_MODEL_SIZE_BYTES;

} // namespace moodboost::chatguard

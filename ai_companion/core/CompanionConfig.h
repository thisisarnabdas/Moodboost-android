// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDir>
#include <QStandardPaths>
#include <QString>
#include <QtGlobal>

#include <array>
#include <string_view>

namespace moodboost::companion::config {

// PRIVATE C++ only. None of these values are exposed as QML properties or
// user-visible strings. This table is the single compiled-in source of
// truth for the companion model manifest; data/ai_models.json carries
// the same pinned values for the Android profile list. Keep the two in sync.
//
// Model: taobao-mnn/MNN-Pocket-0.3B-MNN (Apache-2.0), pinned to an exact
// revision. Every file is size- and SHA-256-verified at download time.
// No fallback mirror is configured: none was verified to serve identical
// bytes for this revision.
inline constexpr std::string_view kModelRepo = "taobao-mnn/MNN-Pocket-0.3B-MNN";
inline constexpr std::string_view kModelRevision =
    "05e05fd35206c6b1f9c662e7c8e56af21cd6b836";
inline constexpr std::string_view kModelBaseUrl =
    "https://huggingface.co/taobao-mnn/MNN-Pocket-0.3B-MNN/resolve/"
    "05e05fd35206c6b1f9c662e7c8e56af21cd6b836/";

struct ModelFileSpec {
    std::string_view name;
    qint64 sizeBytes;
    std::string_view sha256Hex;
};

// Ordered smallest-first: the downloader fetches sequentially in size
// order so a broken manifest/network fails fast on a tiny file instead
// of after the 171 MB weight file.
inline constexpr std::array<ModelFileSpec, 5> kModelFiles{{
    {"config.json", 502,
     "801311d0461dceffb4fe06f71a38b8ffb9616022626109537d3343ecc747619f"},
    {"llm_config.json", 3237,
     "64e1b9fc5905fc9e91a8b2007c225b70dc82ffb183ecdb4bfc28e01ac42adc45"},
    {"llm.mnn", 953112,
     "d42a7d9c7152b45b2b6805f9a5ab6dd95c485ad718be88ec723087d4f5d71d7c"},
    {"tokenizer.mtok", 1710861,
     "9f806cad88e8be82e0ca3868903f3528eb1ffcbe4de1437e20549b94fccb4440"},
    {"llm.mnn.weight", 171481330,
     "c9e0f2950718c057aeb2c20e5b8dd669cd02477c6c355b46d153256a312a248d"},
}};
inline constexpr qint64 kModelTotalSizeBytes = 174149042LL;
static_assert([] {
    qint64 total = 0;
    for (const ModelFileSpec& file : kModelFiles) {
        total += file.sizeBytes;
    }
    return total;
}() == kModelTotalSizeBytes);

// Android deviation from desktop (150 MiB): publishing is a same-volume
// rename (no second copy) and cheap phones are routinely near-full, so
// 16 MiB headroom avoids refusing downloads that would safely succeed.
inline constexpr qint64 kFreeSpaceMarginBytes = 16LL * 1024 * 1024;
inline constexpr qint64 kNetworkTimeoutMs = 60'000;
inline constexpr int kRetryBaseDelayMs = 1'000;
inline constexpr int kRetryMaxDelayMs = 30'000;
inline constexpr int kMaxRetryAttempts = 12;
inline constexpr qint64 kFsyncIntervalBytes = 8LL * 1024 * 1024;
inline constexpr qint64 kFsyncIntervalMs = 2'000;

inline constexpr int kAndroidContextSize = 2048;
inline constexpr int kDesktopContextSize = 4096;
inline constexpr int kMobileThreadsMin = 2;
inline constexpr int kMobileThreadsMax = 4;
inline constexpr int kDesktopThreadsMin = 4;
inline constexpr int kDesktopThreadsMax = 8;
inline constexpr int kInactivityUnloadMs = 3 * 60 * 1000;
inline constexpr int kGenerationTimeoutMs = 180 * 1000;

/// Opaque on-device storage root for the companion model. The installed
/// model is the `model` folder inside it; downloads stage into the
/// sibling `model.part` folder so publishing is a same-volume rename.
inline QString storageDirectory()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
        .filePath(QStringLiteral("companion"));
}

inline QString finalModelDir()
{
    return QDir(storageDirectory()).filePath(QStringLiteral("model"));
}

inline QString stagingModelDir()
{
    return QDir(storageDirectory()).filePath(QStringLiteral("model.part"));
}

} // namespace moodboost::companion::config

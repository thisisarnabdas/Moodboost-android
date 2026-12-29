// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ChatGuardVersion.h"
#include "FastRules.h"
#include "Stage1LinearModel.h"
#include "Types.h"

#include <QString>

#include <cstddef>
#include <expected>
#include <span>

namespace moodboost::chatguard {

struct ModerationEngineOptions {
    /// Optional emergency blocklist. When `useDefaultBlocklist` is true and
    /// this path is empty, `<AppDataLocation>/chatguard_blocklist.txt` is used.
    QString blocklistPath;
    bool useDefaultBlocklist = true;
};

/// Layer 0 + Layer 1 moderation pipeline with per-language thresholds and
/// distress protection. Not thread-safe: use it from one dedicated worker
/// thread (see ChatModerator).
class ModerationEngine {
public:
    [[nodiscard]] static std::expected<ModerationEngine, LoadError>
    loadFromFile(const QString& stage1FilePath,
                 ModerationEngineOptions options = {});

    [[nodiscard]] static std::expected<ModerationEngine, LoadError>
    loadFromBytes(std::span<const std::byte> stage1Bytes,
                  ModerationEngineOptions options = {});

    [[nodiscard]] ModerationResult moderate(const QString& rawText);

    [[nodiscard]] const Stage1Config& config() const noexcept { return m_stage1.config(); }
    [[nodiscard]] bool blocklistLoaded() const noexcept { return m_rules.hasBlocklistTerms(); }

    void reloadBlocklist(const QString& path) { (void)m_rules.loadBlocklist(path); }
    void releaseScratch() { m_stage1.releaseScratch(); }

    /// Language routing for per-language thresholds. Mirrored by
    /// detect_language() in python/policy.py.
    [[nodiscard]] static Language detectLanguage(const QString& normalized);
    /// First-person distress markers. Mirrored by is_distress() in
    /// python/policy.py.
    [[nodiscard]] static bool isDistress(const QString& normalized);

private:
    ModerationEngine(Stage1LinearModel stage1, FastRules rules);

    Stage1LinearModel m_stage1;
    FastRules m_rules;
};

} // namespace moodboost::chatguard

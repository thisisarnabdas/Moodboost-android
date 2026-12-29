// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "FastRules.h"
#include "Stage1LinearModel.h"
#include "Types.h"

#include <QString>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>

namespace moodboost::chatguard {

struct ModerationEngineOptions {
    /// Optional emergency blocklist. When `useDefaultBlocklist` is true and
    /// this path is empty, `<AppDataLocation>/chatguard_blocklist.txt` is used.
    QString blocklistPath;
    bool useDefaultBlocklist = true;
    // Android port: no Stage 2 / ONNX options. The desktop Stage2OnnxModel
    // (and its runtime + model download) is deliberately excluded so cheap
    // Android devices carry only the Stage 1 linear model. Thresholds are
    // unchanged (nudge 0.45 / block 0.85, from the asset config).
};

/// Layer 0 + Layer 1 moderation pipeline (Android: Stage 1 only).
/// Not thread-safe: use it from one thread at a time (TorChat uses it
/// synchronously on the GUI thread; see src/TorChat.cpp).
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
    /// Always false on Android (no Stage 2); kept for desktop API parity.
    [[nodiscard]] static constexpr bool stage2Active() noexcept { return false; }
    [[nodiscard]] bool blocklistLoaded() const noexcept { return m_rules.hasBlocklistTerms(); }

    void reloadBlocklist(const QString& path) { (void)m_rules.loadBlocklist(path); }
    void releaseScratch() { m_stage1.releaseScratch(); }

private:
    ModerationEngine(Stage1LinearModel stage1, FastRules rules);

    Stage1LinearModel m_stage1;
    FastRules m_rules;
};

} // namespace moodboost::chatguard

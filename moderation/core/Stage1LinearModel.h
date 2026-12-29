// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Types.h"

#include <QString>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace moodboost::chatguard {

struct LanguageThresholds {
    float nudge = 0.45F;
    float block = 0.85F;
};

struct Stage1Config {
    std::uint32_t featureCount = 0;
    std::uint8_t charMinN = 3;
    std::uint8_t charMaxN = 6;
    std::uint8_t wordMinN = 1;
    std::uint8_t wordMaxN = 2;
    float bias = 0.0F;
    /// Anti-evasion / Banglish-fold views trigger at or above this score.
    float grayZoneLow = 0.25F;
    float idfScale = 1.0F;
    float weightScale = 1.0F;
    /// Per-language policy thresholds, indexed by Language. English blocks
    /// lower (measured recall weak, FPR ~0); Bangla/Banglish block higher
    /// (measured negative bias). Stored in the CGM v2 header.
    std::array<LanguageThresholds, 3> thresholds{{
        {0.35F, 0.65F}, // English
        {0.50F, 0.80F}, // Bangla
        {0.50F, 0.85F}, // Banglish
    }};

    [[nodiscard]] const LanguageThresholds& thresholdsFor(Language language) const noexcept
    {
        return thresholds[static_cast<std::size_t>(language)];
    }
    /// Default (English) pair, for callers that do not route by language.
    [[nodiscard]] float thresholdNudge() const noexcept { return thresholds[0].nudge; }
    [[nodiscard]] float thresholdBlock() const noexcept { return thresholds[0].block; }
};

struct Stage1Feature {
    std::uint64_t hash = 0;
    float idf = 1.0F;
    float weight = 0.0F;
};

static_assert(sizeof(Stage1Feature) == 16);
static_assert(std::is_trivially_copyable_v<Stage1Feature>);

/// Unified multilingual TF-IDF + Logistic Regression model. One feature table
/// serves Bangla script, Romanized Bangla, English, and code-switching without
/// script routing.
class Stage1LinearModel {
public:
    static constexpr std::array<char, 4> kMagic{'C', 'G', 'M', '1'};
    static constexpr std::uint16_t kVersion = 2;
    static constexpr std::uint16_t kHeaderBytes = 64;
    static constexpr std::size_t kFeatureBytes = 16;
    static constexpr std::size_t kChecksumBytes = 8;
    static constexpr std::uint32_t kMaxFeatureCount = 100000;

    [[nodiscard]] static std::expected<Stage1LinearModel, LoadError>
    loadFromBytes(std::span<const std::byte> data);

    [[nodiscard]] static std::expected<Stage1LinearModel, LoadError>
    loadFromFile(const QString& filePath);

    [[nodiscard]] const Stage1Config& config() const noexcept { return m_config; }
    [[nodiscard]] std::span<const Stage1Feature> features() const noexcept { return m_features; }

    /// Returns P(harmful) after normalising Layer 1 TF-IDF features.
    /// `normalizedText` must already have passed through Normalizer::normalize().
    [[nodiscard]] float predictProbability(const QString& normalizedText);

    /// Releases reusable inference scratch buffers (used on lock).
    void releaseScratch();

private:
    struct Match {
        double tfidf = 0.0;
        float weight = 0.0F;
    };

    void appendWordNgrams(std::string_view utf8);
    void appendCharNgrams(std::string_view utf8);
    void appendHash(std::uint64_t hash) { m_hashScratch.push_back(hash); }

    Stage1Config m_config;
    std::vector<Stage1Feature> m_features;

    // Reused across calls so no per-ngram heap allocations occur on the hot path.
    std::vector<std::uint64_t> m_hashScratch;
    std::vector<Match> m_matchScratch;
    std::vector<char32_t> m_codepointScratch;
    std::string m_utf8Scratch;
};

} // namespace moodboost::chatguard

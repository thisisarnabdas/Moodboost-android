// SPDX-License-Identifier: GPL-3.0-or-later
#include "ModerationEngine.h"

#include "ContactInfoGuard.h"
#include "Normalizer.h"

namespace moodboost::chatguard {

ModerationEngine::ModerationEngine(Stage1LinearModel stage1, FastRules rules)
    : m_stage1(std::move(stage1))
    , m_rules(std::move(rules))
{
}

std::expected<ModerationEngine, LoadError>
ModerationEngine::loadFromBytes(std::span<const std::byte> stage1Bytes,
                                ModerationEngineOptions options)
{
    auto stage1 = Stage1LinearModel::loadFromBytes(stage1Bytes);
    if (!stage1.has_value()) {
        return std::unexpected(stage1.error());
    }

    QString blocklistPath = options.blocklistPath;
    if (blocklistPath.isEmpty() && options.useDefaultBlocklist) {
        blocklistPath = FastRules::defaultBlocklistPath();
    }
    FastRules rules(blocklistPath);

    return ModerationEngine(std::move(*stage1), std::move(rules));
}

std::expected<ModerationEngine, LoadError>
ModerationEngine::loadFromFile(const QString& stage1FilePath, ModerationEngineOptions options)
{
    auto stage1 = Stage1LinearModel::loadFromFile(stage1FilePath);
    if (!stage1.has_value()) {
        return std::unexpected(stage1.error());
    }

    QString blocklistPath = options.blocklistPath;
    if (blocklistPath.isEmpty() && options.useDefaultBlocklist) {
        blocklistPath = FastRules::defaultBlocklistPath();
    }
    FastRules rules(blocklistPath);

    return ModerationEngine(std::move(*stage1), std::move(rules));
}

ModerationResult ModerationEngine::moderate(const QString& rawText)
{
    // Contact info (links/phones/e-mail) is blocked before any scoring;
    // TorChatBridge turns this into a notice with no chat-lock penalty.
    if (const auto contact = ContactInfoGuard::evaluate(rawText); contact.has_value()) {
        return *contact;
    }

    const QString normalized = Normalizer::normalize(rawText);

    if (const auto fast = m_rules.evaluate(normalized); fast.has_value()) {
        return *fast;
    }

    const Stage1Config& cfg = m_stage1.config();
    float score = m_stage1.predictProbability(normalized);
    std::uint8_t stageUsed = kStageLinear;
    const char* reason = kReasonStage1;

    // Anti-evasion views (leetspeak, spaced/punctuated letters, homoglyphs):
    // scored only for gray-zone messages or when evasion markers are
    // present, so clean messages on low-end devices cost exactly one pass.
    // Views are code-only; the model asset does not grow.
    if (score < cfg.thresholdBlock
        && (score >= cfg.stage2Low || Normalizer::hasEvasionMarkers(normalized))) {
        for (const QString& view : Normalizer::evasionViews(normalized)) {
            const float viewScore = m_stage1.predictProbability(view);
            if (viewScore > score) {
                score = viewScore;
                reason = kReasonStage1Evasion;
            }
        }
    }

    // Banglish folding view (spelling variants: bokaa/buka -> boka):
    // scored only for gray-zone messages or when fold markers are
    // present, so clean English/Bangla messages cost exactly one pass.
    if (score < cfg.thresholdBlock
        && (score >= cfg.stage2Low || Normalizer::hasBanglishFoldMarkers(normalized))) {
        const QString folded = Normalizer::banglishFoldView(normalized);
        if (folded != normalized) {
            const float viewScore = m_stage1.predictProbability(folded);
            if (viewScore > score) {
                score = viewScore;
                reason = kReasonStage1BanglishFold;
            }
        }
    }

    // Android: no Stage 2 pass; the Stage 1 score above is final.

    const Action action = actionForScore(score, cfg.thresholdNudge, cfg.thresholdBlock);
    return ModerationResult{action, score, stageUsed, QString::fromLatin1(reason)};
}

} // namespace moodboost::chatguard

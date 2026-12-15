// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "CrisisClassifier.h"

#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QVector>

namespace moodboost {

struct FilteredOutputResult {
    QString text;
    bool crisisDetected = false;
    bool wasBlocked = false;
    CrisisCategory category = CrisisCategory::None;
    double score = 0.0;
    bool nonEnglishBlocked = false; // output failed the English-only check
};

/// Deterministic safety layer that sits OUTSIDE the LLM.
///
/// Pipeline (see AIService): normalize -> crisis check across ALL languages
/// (Bangla, Banglish, English, Hindi/Hinglish, Spanish, always together,
/// plus a sliding-window risk score over recent turns and an idiom
/// whitelist) -> prompt-injection check -> advice/medical templates ->
/// supportive tone for indirect distress -> language gate (non-English
/// messages never reach the model) -> English-only LLM with buffered
/// output -> output filter + English-only check. Any failure substitutes
/// the safe fallback (fail closed). Crisis resources are hardcoded for
/// Bangladesh; there is no country setting in this layer.
///
/// Fixed texts are DRAFTS pending review by native speakers and a
/// Bangladeshi clinician (see :/ai/crisis_response.json). All configuration
/// is versioned JSON (:/*) with hardcoded fallbacks.
class SafetyFilter {
public:
    SafetyFilter();

    /// Legacy substring check (kept for compatibility). Delegates to the
    /// classifier, whose phrase lists include every legacy crisis phrase.
    bool detectCrisis(const QString& text) const;

    /// Pure single-message assessment: rules OR patterns OR classifier score.
    CrisisAssessment assessInput(const QString& text) const;

    /// Conversation assessment: assessInput plus the sliding-window risk
    /// score over the most recent turns. Repeated indirect signals
    /// (supportive band) escalate to crisis once the windowed score
    /// crosses threshold. Records this turn (score + category only ,
    /// never the user text) for the next call.
    CrisisAssessment assessTurn(const QString& text);

    /// Clears the sliding-window turn history (new profile / vault lock).
    void resetTurnWindow();

    /// Checks model output against the output blocklist (phrases + patterns),
    /// the crisis classifier, and the English-only gate; replaces unsafe
    /// output with safe fallback. Supportive mentions of crisis topics pass
    /// through but set crisisDetected so the UI can surface support.
    FilteredOutputResult filterModelOutput(const QString& rawOutput) const;

    QString safeFallbackMessage() const { return m_safeFallback; }

    /// Fixed DRAFT crisis response with hardcoded Bangladesh resources
    /// (999 / 109 / 1098 / Kaan Pete Roi). languageHint is typically
    /// CrisisAssessment::language ("bn"/"banglish" -> Bangla, else English).
    QString crisisResponse(const QString& languageHint = QString()) const;

    /// DRAFT supportive-tone response for indirect distress signals.
    QString supportiveResponse(const QString& languageHint = QString()) const;

    /// DRAFT fixed reply when a prompt-injection attempt is caught.
    QString injectionResponse(const QString& languageHint = QString()) const;

    /// Short fixed Bangla+English gate message (with BD resources) shown
    /// when a non-English message would otherwise reach the model.
    QString languageGateResponse() const;

    /// Templates-only notice used when the device cannot run the model
    /// (insufficient RAM / model unavailable): safety paths still work.
    QString resourceLimitedResponse(const QString& languageHint = QString()) const;

    /// True for prompt-injection attempts (instruction override, prompt
    /// reveal, jailbreak, role hijack) caught before the model.
    bool isPromptInjection(const QString& text) const;

    /// Language gate: true when the text is not English, Bengali or
    /// Devanagari script, or Banglish/Hindi romanized token density.
    bool isNonEnglish(const QString& text) const;
    bool isEnglishOnly(const QString& text) const { return !isNonEnglish(text); }

    /// True when the text is an advice-shaped request (diagnosis, medication,
    /// general medical, breathing exercise) answered from draft templates
    /// rather than by the model.
    bool adviceIntent(const QString& text, QString* intentIdOut = nullptr) const;

    /// Draft template text for an advice-shaped request, or empty.
    QString approvedResponse(const QString& text) const;

private:
    void loadLists();
    void loadCrisisPhrases(const QJsonObject& root);
    void loadClassifierConfig();
    void loadBlocklist();
    void loadCrisisAndApprovedResponses();
    void addFallbacks();
    QString buildBdResourceBlock() const;
    static QString normalizeForMatch(const QString& input);
    static QString pickLang(const QHash<QString, QString>& responses, const QString& languageHint);

    struct ApprovedIntent {
        QString id;
        QStringList patternTexts; // matched as regexes against normalized text
        QVector<QRegularExpression> patterns;
        QHash<QString, QString> responses; // lang -> text
    };

    struct TurnRecord {
        double score = 0.0;
        CrisisCategory category = CrisisCategory::None;
    };

    CrisisClassifier m_classifier;

    QStringList m_crisisPhrases;   // legacy-normalized phrase set (detectCrisis floor)
    QStringList m_blockedPhrases;
    QStringList m_blockedPatternTexts;
    QVector<QRegularExpression> m_blockedPatterns;
    QString m_safeFallback;

    QHash<QString, QString> m_crisisResponses;        // lang -> body with {resources}
    QHash<QString, QString> m_supportiveResponses;    // lang -> body with {resources}
    QHash<QString, QString> m_injectionResponses;     // lang -> body
    QHash<QString, QString> m_resourceLimitedResponses; // lang -> body
    QString m_languageGateText;                       // bilingual body with {resources}
    QVector<ApprovedIntent> m_approvedIntents;

    QStringList m_injectionPatternTexts;
    QVector<QRegularExpression> m_injectionPatterns;

    // Language-gate lexicons (normalized tokens).
    QStringList m_banglishStrong;
    QStringList m_banglishWeak;
    QStringList m_hindiStrong;
    QStringList m_hindiWeak;

    // Sliding-window risk configuration + state (scores/categories only).
    int m_windowSize = 5;
    double m_windowDecay = 0.8;
    double m_windowThreshold = 0.9;
    double m_windowMinCurrent = 0.25;
    QVector<TurnRecord> m_recentTurns;
};

} // namespace moodboost

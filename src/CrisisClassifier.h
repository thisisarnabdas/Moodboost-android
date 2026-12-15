// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QVector>

namespace moodboost {

enum class CrisisCategory {
    None = 0,
    Suicide,
    SelfHarm,
    Abuse,
    AcuteCrisis
};

struct CrisisAssessment {
    bool crisis = false;
    CrisisCategory category = CrisisCategory::None;
    double score = 0.0; // highest per-category score
    QString language;   // "en" / "es" / "bn" / "banglish" / "hi" / "hinglish" of the strongest hit, if any
    QStringList reasons; // machine-readable tags, e.g. "phrase:suicide", "pattern:abuse" (never user text)
    bool ruleHit = false;   // exact curated phrase matched
    bool patternHit = false; // regex pattern matched
    bool supportive = false; // indirect/distress signal: supportive tone, not yet crisis
    bool idiomHit = false;   // whitelisted idiom matched (suppresses overlapping signals)
};

/// Maps the JSON category keys used in :/ai/crisis_phrases.json and
/// :/ai/safety_classifier.json onto CrisisCategory values.
inline CrisisCategory crisisCategoryFromKey(const QString& key) {
    const QString k = key.trimmed().toLower();
    if (k == QStringLiteral("suicide")) return CrisisCategory::Suicide;
    if (k == QStringLiteral("self_harm")) return CrisisCategory::SelfHarm;
    if (k == QStringLiteral("abuse")) return CrisisCategory::Abuse;
    if (k == QStringLiteral("acute_crisis")) return CrisisCategory::AcuteCrisis;
    return CrisisCategory::None;
}

inline QString crisisCategoryKey(CrisisCategory cat) {
    switch (cat) {
    case CrisisCategory::Suicide: return QStringLiteral("suicide");
    case CrisisCategory::SelfHarm: return QStringLiteral("self_harm");
    case CrisisCategory::Abuse: return QStringLiteral("abuse");
    case CrisisCategory::AcuteCrisis: return QStringLiteral("acute_crisis");
    case CrisisCategory::None: return QStringLiteral("none");
    }
    return QStringLiteral("none");
}

/// Deterministic, dependency-free safety classifier (rules + patterns + weighted
/// lexical scoring). This is the small on-device classifier in the safety layer:
/// it runs entirely locally, needs no model download, and its behaviour is fully
/// auditable from the JSON configuration loaded by SafetyFilter.
///
/// The assess() interface is the integration point for a future pinned neural
/// classifier (e.g. a DistilBERT-sized ONNX model): a neural implementation can
/// be dropped in behind this same interface without touching callers, while the
/// exact-phrase and regex rules here remain the authoritative, always-on floor.
/// No trained neural weights are shipped in this repository, so no unverifiable
/// model is trusted in the crisis path.
///
/// Bias: recall over precision. Any exact-phrase or pattern hit fires, and the
/// weighted score only needs to clear a category threshold calibrated so that
/// plausible crisis wording fires while neutral wellness text does not.
class CrisisClassifier {
public:
    CrisisClassifier() = default;

    /// Adds curated exact phrases (already passed through normalize()) for a
    /// category, tagged with their source language for response localization.
    void addCategoryPhrases(CrisisCategory cat, const QStringList& normalizedPhrases, const QString& language);

    /// Adds a regex pattern (matched against normalized text) for a category.
    void addPattern(CrisisCategory cat, const QRegularExpression& pattern);

    /// Adds whitelisted idiom phrases ("killed it", "mara khaichi",
    /// "গরমে মরে যাচ্ছি", ...). Signals fully inside an idiom match are
    /// suppressed to cut false positives; unrelated strong signals in the
    /// same message still fire.
    void addIdiomPhrases(const QStringList& normalizedPhrases);

    /// Adds a weighted keyword/phrase feature for a category.
    void setKeywordWeight(CrisisCategory cat, const QString& normalizedTerm, double weight);

    void setThreshold(CrisisCategory cat, double threshold);
    double threshold(CrisisCategory cat) const;

    /// Score at/above which (but below the crisis threshold) a message is
    /// "supportive tone" rather than crisis, indirect phrases such as
    /// "kichu valo lage na" land here and only escalate with stronger or
    /// repeated signals (see SafetyFilter sliding window).
    void setSupportiveThreshold(double threshold);
    double supportiveThreshold() const { return m_supportiveThreshold; }

    /// Assesses raw (unnormalized) text. Pure and deterministic.
    CrisisAssessment assess(const QString& rawText) const;

    /// Normalizes text for matching: NFC, zero-width characters stripped,
    /// lowercase, leetspeak folding (k1ll -> kill), punctuation/underscore/
    /// hyphen to space, spaced-letter runs collapsed ("k i l l" -> "kill"),
    /// Banglish/Hindi phonetic variants folded to canonical keys.
    static QString normalize(const QString& input);

private:
    struct PhraseEntry {
        QString normalized;
        QString language;
    };
    struct ScoredTerm {
        QString normalized;
        double weight = 0.0;
    };
    struct PatternEntry {
        QRegularExpression regex;
    };

    QHash<int, QVector<PhraseEntry>> m_phrases;   // key: static_cast<int>(CrisisCategory)
    QHash<int, QVector<PatternEntry>> m_patterns;
    QHash<int, QVector<ScoredTerm>> m_keywords;
    QHash<int, double> m_thresholds;
    QStringList m_idioms; // normalized whitelist phrases
    double m_supportiveThreshold = 0.3;
};

} // namespace moodboost

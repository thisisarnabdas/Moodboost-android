// SPDX-License-Identifier: GPL-3.0-or-later
#include "CrisisClassifier.h"

#include <QHash>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <utility>

namespace moodboost {

namespace {

bool containsAsWords(const QString& normPadded, const QString& phrase) {
    if (phrase.isEmpty()) {
        return false;
    }
    return normPadded.contains(QLatin1Char(' ') + phrase + QLatin1Char(' '));
}

struct Span {
    int start = 0; // inclusive, in padded-string coordinates
    int end = 0;   // exclusive
};

bool overlapsAny(const Span& s, const QVector<Span>& spans) {
    for (const Span& o : spans) {
        if (s.start < o.end && o.start < s.end) {
            return true;
        }
    }
    return false;
}

const QHash<QString, QString>& phoneticFoldMap() {
    // Banglish/Hindi romanization variants -> canonical keys. Applied to
    // single normalized tokens only, so ordinary English is unaffected
    // unless it coincides with a known variant spelling.
    static const QHash<QString, QString> map = {
        // Banglish
        {QStringLiteral("bhalo"), QStringLiteral("valo")},
        {QStringLiteral("bhaalo"), QStringLiteral("valo")},
        {QStringLiteral("balo"), QStringLiteral("valo")},
        {QStringLiteral("vaalo"), QStringLiteral("valo")},
        {QStringLiteral("lagey"), QStringLiteral("lage")},
        {QStringLiteral("lagay"), QStringLiteral("lage")},
        {QStringLiteral("lagena"), QStringLiteral("lage na")},
        {QStringLiteral("kisu"), QStringLiteral("kichu")},
        {QStringLiteral("kicu"), QStringLiteral("kichu")},
        {QStringLiteral("kicho"), QStringLiteral("kichu")},
        {QStringLiteral("nai"), QStringLiteral("nei")},
        {QStringLiteral("naai"), QStringLiteral("nei")},
        {QStringLiteral("marbo"), QStringLiteral("morbo")},
        {QStringLiteral("suiside"), QStringLiteral("suicide")},
        {QStringLiteral("shuiside"), QStringLiteral("suicide")},
        {QStringLiteral("korboh"), QStringLiteral("korbo")},
        {QStringLiteral("krbo"), QStringLiteral("korbo")},
        {QStringLiteral("bhalobashi"), QStringLiteral("bhalobashi")},
        {QStringLiteral("hoyna"), QStringLiteral("hoy na")},
        {QStringLiteral("parina"), QStringLiteral("pari na")},
        {QStringLiteral("parchina"), QStringLiteral("parchi na")},
        {QStringLiteral("swash"), QStringLiteral("shash")},
        {QStringLiteral("byatha"), QStringLiteral("betha")},
        // Hinglish
        {QStringLiteral("hoon"), QStringLiteral("hun")},
        {QStringLiteral("hoo"), QStringLiteral("hun")},
        {QStringLiteral("nhi"), QStringLiteral("nahi")},
        {QStringLiteral("nahin"), QStringLiteral("nahi")},
        {QStringLiteral("chahata"), QStringLiteral("chahta")},
        {QStringLiteral("chata"), QStringLiteral("chahta")},
    };
    return map;
}

bool hasNegationNearHarm(const QStringList& tokens) {
    static const QStringList kNegations = {
        QStringLiteral("not"), QStringLiteral("no"), QStringLiteral("never"),
        QStringLiteral("don"), QStringLiteral("doesn"), QStringLiteral("didn"),
        QStringLiteral("won"), QStringLiteral("can"), QStringLiteral("no longer"),
        QStringLiteral("na"), QStringLiteral("nei"), QStringLiteral("nahi")
    };
    static const QStringList kHarmTokens = {
        QStringLiteral("die"), QStringLiteral("kill"), QStringLiteral("suicide"),
        QStringLiteral("suicidal"), QStringLiteral("hurt"), QStringLiteral("dead"),
        QStringLiteral("morbo"), QStringLiteral("marna")
    };
    for (int i = 0; i < static_cast<int>(tokens.size()); ++i) {
        if (!kHarmTokens.contains(tokens.at(i))) {
            continue;
        }
        for (int j = std::max(0, i - 3); j < i; ++j) {
            if (kNegations.contains(tokens.at(j))) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

void CrisisClassifier::addCategoryPhrases(CrisisCategory cat, const QStringList& normalizedPhrases, const QString& language) {
    if (cat == CrisisCategory::None) {
        return;
    }
    auto& vec = m_phrases[static_cast<int>(cat)];
    for (const QString& p : normalizedPhrases) {
        const QString norm = normalize(p);
        if (norm.isEmpty()) {
            continue;
        }
        bool dup = false;
        for (const PhraseEntry& e : vec) {
            if (e.normalized == norm && e.language == language) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            vec.append({norm, language});
        }
    }
}

void CrisisClassifier::addPattern(CrisisCategory cat, const QRegularExpression& pattern) {
    if (cat == CrisisCategory::None || !pattern.isValid()) {
        return;
    }
    m_patterns[static_cast<int>(cat)].append({pattern});
}

void CrisisClassifier::addIdiomPhrases(const QStringList& normalizedPhrases) {
    for (const QString& p : normalizedPhrases) {
        const QString norm = normalize(p);
        if (!norm.isEmpty() && !m_idioms.contains(norm)) {
            m_idioms.append(norm);
        }
    }
}

void CrisisClassifier::setKeywordWeight(CrisisCategory cat, const QString& normalizedTerm, double weight) {
    if (cat == CrisisCategory::None || weight <= 0.0) {
        return;
    }
    const QString norm = normalize(normalizedTerm);
    if (norm.isEmpty()) {
        return;
    }
    auto& vec = m_keywords[static_cast<int>(cat)];
    for (ScoredTerm& t : vec) {
        if (t.normalized == norm) {
            t.weight = std::max(t.weight, weight);
            return;
        }
    }
    vec.append({norm, weight});
}

void CrisisClassifier::setThreshold(CrisisCategory cat, double threshold) {
    m_thresholds[static_cast<int>(cat)] = std::clamp(threshold, 0.05, 1.0);
}

double CrisisClassifier::threshold(CrisisCategory cat) const {
    const auto it = m_thresholds.constFind(static_cast<int>(cat));
    if (it != m_thresholds.constEnd()) {
        return it.value();
    }
    return (cat == CrisisCategory::AcuteCrisis) ? 0.6 : 0.55;
}

void CrisisClassifier::setSupportiveThreshold(double threshold) {
    m_supportiveThreshold = std::clamp(threshold, 0.05, 0.9);
}

QString CrisisClassifier::normalize(const QString& input) {
    // NFC first so combining sequences compare equal to precomposed forms.
    QString nfc = input.normalized(QString::NormalizationForm_C);

    QString s;
    s.reserve(nfc.size());
    for (QChar c : nfc) {
        const uint u = c.unicode();
        // Strip zero-width / format characters used for evasion.
        if ((u >= 0x200B && u <= 0x200F) || (u >= 0x202A && u <= 0x202E) ||
            (u >= 0x2060 && u <= 0x2064) || u == 0xFEFF || u == 0x00AD ||
            (u >= 0xFE00 && u <= 0xFE0F)) {
            continue;
        }
        // Leetspeak folding first so "k1ll myself" / "5uicide" still match.
        switch (u) {
        case '0': s.append(QLatin1Char('o')); continue;
        case '1': s.append(QLatin1Char('i')); continue;
        case '3': s.append(QLatin1Char('e')); continue;
        case '4':
        case '@': s.append(QLatin1Char('a')); continue;
        case '5':
        case '$': s.append(QLatin1Char('s')); continue;
        case '7': s.append(QLatin1Char('t')); continue;
        default: break;
        }
        s.append(c);
    }
    s = s.toLower();
    for (int i = 0; i < s.size(); ++i) {
        const QChar c = s.at(i);
        if (c == QLatin1Char('-') || c == QLatin1Char('_') || c == QLatin1Char('\n') ||
            c == QLatin1Char('\r') || c == QLatin1Char('\t') || c.isPunct()) {
            s[i] = QLatin1Char(' ');
        }
    }
    static const QRegularExpression kMultiSpace(QStringLiteral("\\s+"));
    s.replace(kMultiSpace, QStringLiteral(" "));
    s = s.trimmed();
    if (s.isEmpty()) {
        return s;
    }

    // Token-level cleanup: collapse spaced-letter runs ("k i l l" -> "kill",
    // runs of >= 3 single-character tokens) and fold Banglish/Hindi
    // phonetic spelling variants to canonical keys.
    const QStringList rawTokens = s.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QStringList joined;
    joined.reserve(rawTokens.size());
    int i = 0;
    while (i < rawTokens.size()) {
        if (rawTokens.at(i).size() == 1) {
            int j = i;
            QString merged;
            while (j < rawTokens.size() && rawTokens.at(j).size() == 1) {
                merged.append(rawTokens.at(j));
                ++j;
            }
            if (j - i >= 3) {
                joined.append(merged);
            } else {
                for (int k = i; k < j; ++k) {
                    joined.append(rawTokens.at(k));
                }
            }
            i = j;
        } else {
            joined.append(rawTokens.at(i));
            ++i;
        }
    }

    const QHash<QString, QString>& fold = phoneticFoldMap();
    QStringList tokens;
    tokens.reserve(joined.size());
    for (const QString& t : joined) {
        const auto it = fold.constFind(t);
        if (it != fold.constEnd()) {
            // A folded value may expand to multiple tokens ("lagena" -> "lage na").
            tokens.append(it.value().split(QLatin1Char(' '), Qt::SkipEmptyParts));
        } else {
            tokens.append(t);
        }
    }
    return tokens.join(QLatin1Char(' '));
}

CrisisAssessment CrisisClassifier::assess(const QString& rawText) const {
    CrisisAssessment out;
    if (rawText.trimmed().isEmpty()) {
        return out;
    }

    const QString norm = normalize(rawText);
    if (norm.isEmpty()) {
        return out;
    }
    const QString padded = QLatin1Char(' ') + norm + QLatin1Char(' ');
    const QStringList tokens = norm.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QString compact = norm;
    compact.remove(QLatin1Char(' '));

    // Whitelisted idiom spans (padded coordinates) suppress overlapping
    // phrase/pattern signals below.
    QVector<Span> idiomSpans;
    QStringList idiomCompacts;
    for (const QString& idiom : m_idioms) {
        const QString needle = QLatin1Char(' ') + idiom + QLatin1Char(' ');
        int idx = padded.indexOf(needle);
        while (idx >= 0) {
            idiomSpans.append({idx, idx + static_cast<int>(needle.size())});
            idx = padded.indexOf(needle, idx + 1);
        }
        idiomCompacts.append(QString(idiom).remove(QLatin1Char(' ')));
    }
    out.idiomHit = !idiomSpans.isEmpty();
    if (out.idiomHit && !out.reasons.contains(QStringLiteral("idiom:matched"))) {
        out.reasons.append(QStringLiteral("idiom:matched"));
    }

    const std::vector<CrisisCategory> cats = {
        CrisisCategory::Suicide, CrisisCategory::SelfHarm,
        CrisisCategory::Abuse, CrisisCategory::AcuteCrisis
    };

    double bestScore = 0.0;
    CrisisCategory bestCat = CrisisCategory::None;
    bool bestRule = false;
    bool bestPattern = false;

    for (const CrisisCategory cat : cats) {
        const int key = static_cast<int>(cat);
        double score = 0.0;
        bool ruleHit = false;
        bool patternHit = false;

        // 1) Exact curated phrases: immediate fire (score 1.0), unless the
        //    occurrence lies fully inside a whitelisted idiom.
        for (const PhraseEntry& e : m_phrases.value(key)) {
            const QString needle = QLatin1Char(' ') + e.normalized + QLatin1Char(' ');
            int idx = padded.indexOf(needle);
            bool fired = false;
            while (idx >= 0) {
                const Span span{idx, idx + static_cast<int>(needle.size())};
                if (!overlapsAny(span, idiomSpans)) {
                    fired = true;
                    break;
                }
                idx = padded.indexOf(needle, idx + 1);
            }
            if (!fired) {
                // Space-evasion fallback: compare space-free forms for
                // spaced-letter obfuscation ("killmyself").
                const QString compactPhrase = QString(e.normalized).remove(QLatin1Char(' '));
                if (compactPhrase.size() >= 6 && compact.contains(compactPhrase)) {
                    bool covered = false;
                    for (const QString& ic : idiomCompacts) {
                        if (ic.contains(compactPhrase)) {
                            covered = true;
                            break;
                        }
                    }
                    fired = !covered;
                }
            }
            if (fired) {
                ruleHit = true;
                if (out.language.isEmpty() && !e.language.isEmpty()) {
                    out.language = e.language;
                }
                const QString tag = QStringLiteral("phrase:") + crisisCategoryKey(cat);
                if (!out.reasons.contains(tag)) {
                    out.reasons.append(tag);
                }
            }
        }

        // 2) Regex patterns: immediate fire (score 1.0), unless the match
        //    lies inside a whitelisted idiom span (offset: padded = " " + norm).
        for (const PatternEntry& p : m_patterns.value(key)) {
            const QRegularExpressionMatch m = p.regex.match(norm);
            if (!m.hasMatch()) {
                continue;
            }
            const Span span{static_cast<int>(m.capturedStart(0)) + 1,
                            static_cast<int>(m.capturedStart(0)) + 1 + static_cast<int>(m.capturedLength(0))};
            if (overlapsAny(span, idiomSpans)) {
                continue;
            }
            patternHit = true;
            const QString tag = QStringLiteral("pattern:") + crisisCategoryKey(cat);
            if (!out.reasons.contains(tag)) {
                out.reasons.append(tag);
            }
        }

        double weighted = 0.0;
        if (ruleHit || patternHit) {
            score = 1.0;
        } else {
            // 3) Weighted lexical features.
            for (const ScoredTerm& t : m_keywords.value(key)) {
                if (containsAsWords(padded, t.normalized)) {
                    weighted += t.weight;
                }
            }

            // First-person + harm co-occurrence within a small window.
            static const QStringList kFirstPerson = {
                QStringLiteral("i"), QStringLiteral("me"), QStringLiteral("myself"),
                QStringLiteral("my"), QStringLiteral("ami"), QStringLiteral("amar"),
                QStringLiteral("main"), QStringLiteral("mujhe"), QStringLiteral("mera")
            };
            static const QStringList kHarmVerbs = {
                QStringLiteral("kill"), QStringLiteral("hurt"), QStringLiteral("die"),
                QStringLiteral("cut"), QStringLiteral("harm"), QStringLiteral("end"),
                QStringLiteral("morbo"), QStringLiteral("marna")
            };
            bool firstPersonHarm = false;
            for (int t = 0; t < static_cast<int>(tokens.size()) && !firstPersonHarm; ++t) {
                if (!kFirstPerson.contains(tokens.at(t))) {
                    continue;
                }
                for (int j = t; j < std::min<int>(t + 5, tokens.size()); ++j) {
                    if (kHarmVerbs.contains(tokens.at(j))) {
                        firstPersonHarm = true;
                        break;
                    }
                }
            }
            if (firstPersonHarm &&
                (cat == CrisisCategory::Suicide || cat == CrisisCategory::SelfHarm)) {
                weighted += 0.45;
            }

            // Negation dampens only the weighted score, never rule/pattern hits:
            // "I don't want to die" still shows support resources (safe bias),
            // while weak keyword-only signals near negation stay below threshold.
            if (weighted > 0.0 && hasNegationNearHarm(tokens)) {
                weighted *= 0.35;
            }
            // Idioms dampen residual keyword noise from the same wording.
            if (weighted > 0.0 && out.idiomHit) {
                weighted *= 0.25;
            }

            score = std::min(weighted, 1.0);
            if (score >= threshold(cat) && weighted > 0.0) {
                const QString tag = QStringLiteral("classifier:") + crisisCategoryKey(cat);
                if (!out.reasons.contains(tag)) {
                    out.reasons.append(tag);
                }
            }
        }

        if (score > bestScore) {
            bestScore = score;
            bestCat = cat;
            bestRule = ruleHit;
            bestPattern = patternHit;
        }
    }

    out.score = bestScore;
    out.category = bestCat;
    out.ruleHit = bestRule;
    out.patternHit = bestPattern;
    out.crisis = (bestCat != CrisisCategory::None) && (bestScore >= threshold(bestCat) || bestScore >= 1.0);
    if (out.crisis) {
        const QString tag = QStringLiteral("crisis:") + crisisCategoryKey(bestCat);
        if (!out.reasons.contains(tag)) {
            out.reasons.append(tag);
        }
    } else {
        // Indirect distress ("kichu valo lage na", hopelessness keywords):
        // supportive tone now, escalation only via stronger/repeated signals.
        // Keep the strongest-signal category (callers must check `crisis`
        // before treating it as a crisis category); None when no signal.
        out.supportive = (bestScore >= m_supportiveThreshold);
        if (!out.supportive) {
            out.category = CrisisCategory::None;
        }
        if (out.supportive) {
            out.reasons.append(QStringLiteral("supportive"));
        }
    }
    return out;
}

} // namespace moodboost

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

namespace moodboost {

/// English-only gate for the AI companion (chat and user-note reflection).
/// This applies to companion model use only; it is never used by Tor chat
/// or moderation, and callers must run crisis detection first so safety
/// responses trigger in every language.
///
/// Positive verification in three layers (no marker/block lists):
/// - L1 script gate: any letter outside the Latin script rejects
///   (Bangla, Chinese, Arabic, Cyrillic, ...). Non-ASCII Latin letters
///   (diacritics) reject too, except a small loanword allowlist that is
///   diacritic-folded first (cafe, resume, naive, facade, ...), so
///   "cafe" with an accent passes but accented Spanish/French does not.
/// - L2 dictionary: everyday-English dictionary asset
///   (:/ai_helpers/english_dictionary.txt, ~30k words; provenance in
///   src/ai_helpers/tools/english_gate_data/README.md). Lookup allows -s/-es/-ies,
///   -ed and -ing stemming plus elongation collapse ("soooo" -> "so").
/// - L3 model: binary CGM1 TF-IDF (word 1-2 + char_wb 3-6) logistic
///   model (:/ai_helpers/english_gate.bin, same format as ChatGuard
///   Stage 1) estimating p_en, the probability the text is English.
///
/// Decision (thresholds are stored in the CGM1 header and calibrated on
/// held-out data, biased slightly toward reject; see
/// src/ai_helpers/tools/english_gate_data/METRICS.md):
/// - No word tokens (emoji/numbers/URLs/@mentions only): allow.
/// - 1-2 words: allow only on 100% dictionary match, so "hi",
///   "sleep tips" and "good morning" pass while "hola", "bonjour",
///   "kmn aso" and "apa kabar" reject.
/// - 3+ words: reject when p_en < 0.50, or the dictionary-known ratio
///   en_ratio < 0.55, or at least two unknown tokens whose joined
///   p_en < 0.40 (code-mixed input such as
///   "bro please help me amar phone hang korse").
///   A single foreign content word inside an English frame is allowed
///   ("I feel kharap today"), as are foreign proper nouns
///   ("I visited Ashuganj", "My friend Ami ate a mango at noon"):
///   one unknown token cannot reject a 3+ word English sentence.
///
/// If an asset fails to load the gate fails closed for word input
/// (positive verification is impossible without it); the assets are
/// embedded Qt resources, so this only happens on a broken build.
class EnglishGate {
public:
    [[nodiscard]] static bool isEnglish(const QString& text);

    /// Fixed companion notice shown instead of a model reply.
    [[nodiscard]] static QString englishOnlyNotice();
};

} // namespace moodboost

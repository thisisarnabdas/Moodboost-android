// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>

namespace moodboost::chatguard {

/// Layer 0 text normalizer. The C++ implementation and `python/normalize.py`
/// must produce identical output for every input; `tests/normalization_golden.json`
/// locks the shared behavior down.
class Normalizer {
public:
    [[nodiscard]] static QString normalize(const QString& input);

    /// Extra scored views of an already-normalized message that undo common
    /// evasions: leetspeak (1d10t), spaced letters (i d i o t), punctuated
    /// letters (i.d.i.o.t), and Cyrillic/Greek homoglyphs. Returns only
    /// views that differ from the input; empty for clean text. Code-only,
    /// no model weight. Mirrored by evasion_views() in python/normalize.py.
    [[nodiscard]] static QStringList evasionViews(const QString& normalized);

    /// Cheap single-pass check for evasion markers, so clean messages
    /// never pay for view generation on low-end devices.
    [[nodiscard]] static bool hasEvasionMarkers(const QString& normalized);

    /// Banglish (Romanized Bangla) spelling-canonicalization view:
    /// variant dictionary (bokaa/buka -> boka) plus digraph/vowel folds
    /// (sh->s, ph->f, z->j, doubled vowels collapsed). Latin-script
    /// tokens only; Bangla script is untouched and common English words
    /// are exception-protected (school/phone/zoo/ship). Returns the
    /// folded string (may equal the input). Mirrored by fold_banglish()
    /// in python/normalize.py.
    [[nodiscard]] static QString banglishFoldView(const QString& normalized);

    /// Cheap gate for the fold view: true iff some Latin token hits the
    /// variant dictionary or carries a Banglish digraph (chh/ph/sh/zh/z),
    /// doubled vowel, hh, or trailing h after a vowel. Doubled
    /// consonants alone do not trigger, so clean English/Bangla messages
    /// never pay for the extra scoring pass.
    [[nodiscard]] static bool hasBanglishFoldMarkers(const QString& normalized);
};

} // namespace moodboost::chatguard

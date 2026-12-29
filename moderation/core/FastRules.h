// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Types.h"

#include <QString>
#include <QStringList>

#include <optional>

namespace moodboost::chatguard {

/// Layer 0 fast rules that run on normalized text before TF-IDF inference:
/// empty input, an optional emergency blocklist, repeated-token floods, and
/// URL floods.
class FastRules {
public:
    explicit FastRules(QString blocklistPath = {});

    /// Default optional blocklist: `<AppDataLocation>/chatguard_blocklist.txt`.
    [[nodiscard]] static QString defaultBlocklistPath();

    /// (Re)load the optional blocklist. Missing files simply clear the list.
    bool loadBlocklist(const QString& path);
    [[nodiscard]] QString blocklistPath() const { return m_blocklistPath; }

    /// Returns a completed decision for fast-path hits, or nullopt to continue
    /// to Layer 1. `normalizedText` must come from Normalizer::normalize().
    [[nodiscard]] std::optional<ModerationResult>
    evaluate(const QString& normalizedText) const;

    [[nodiscard]] bool hasBlocklistTerms() const { return !m_blocklistTerms.isEmpty(); }

private:
    QString m_blocklistPath;
    QStringList m_blocklistTerms;
};

} // namespace moodboost::chatguard

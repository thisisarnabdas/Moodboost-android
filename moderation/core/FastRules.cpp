// SPDX-License-Identifier: GPL-3.0-or-later
#include "FastRules.h"

#include "Normalizer.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QStandardPaths>
#include <QStringView>
#include <QVarLengthArray>

#include <algorithm>

namespace moodboost::chatguard {

namespace {

constexpr qsizetype kFloodBlockRun = 6;
constexpr qsizetype kFloodNudgeRun = 4;

bool isPlaceholderToken(QStringView token)
{
    return token == QLatin1String("<URL>") || token == QLatin1String("<EMAIL>")
           || token == QLatin1String("<USER>") || token == QLatin1String("<PHONE>");
}

// Equivalent to (" " + text + " ").contains(" " + term + " ") for terms
// without leading/trailing spaces (normalized blocklist terms never have
// any), but allocates nothing: previously both padded strings were rebuilt
// for every term on every message.
bool containsBlocklistTerm(QStringView text, const QString& term)
{
    if (term.isEmpty()) {
        return false;
    }
    if (term.front() == QLatin1Char(' ') || term.back() == QLatin1Char(' ')) {
        const QString paddedText = QStringLiteral(" ") + text.toString() + QLatin1Char(' ');
        const QString paddedTerm = QStringLiteral(" ") + term + QLatin1Char(' ');
        return paddedText.contains(paddedTerm);
    }
    qsizetype from = 0;
    while (true) {
        const qsizetype at = text.indexOf(QStringView(term), from);
        if (at < 0) {
            return false;
        }
        const qsizetype end = at + term.size();
        const bool leftOk = at == 0 || text.at(at - 1) == QLatin1Char(' ');
        const bool rightOk = end == text.size() || text.at(end) == QLatin1Char(' ');
        if (leftOk && rightOk) {
            return true;
        }
        from = at + 1;
    }
}

} // namespace

FastRules::FastRules(QString blocklistPath)
    : m_blocklistPath(std::move(blocklistPath))
{
    if (!m_blocklistPath.isEmpty()) {
        loadBlocklist(m_blocklistPath);
    }
}

QString FastRules::defaultBlocklistPath()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(dir).filePath(QStringLiteral("chatguard_blocklist.txt"));
}

bool FastRules::loadBlocklist(const QString& path)
{
    m_blocklistPath = path;
    m_blocklistTerms.clear();
    if (path.isEmpty()) {
        return false;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }

    QHash<QString, bool> seen;
    while (!file.atEnd()) {
        QString line = QString::fromUtf8(file.readLine());
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        const QString normalized = Normalizer::normalize(line);
        if (normalized.isEmpty() || seen.contains(normalized)) {
            continue;
        }
        seen.insert(normalized, true);
        m_blocklistTerms.append(normalized);
    }
    std::sort(m_blocklistTerms.begin(), m_blocklistTerms.end());
    return true;
}

std::optional<ModerationResult> FastRules::evaluate(const QString& normalizedText) const
{
    const QStringView trimmed = QStringView(normalizedText).trimmed();
    if (trimmed.isEmpty()) {
        return ModerationResult{Action::Allow, 0.0f, kStageFastRules, QString::fromLatin1(kReasonEmpty)};
    }

    for (const QString& term : m_blocklistTerms) {
        if (containsBlocklistTerm(trimmed, term)) {
            return ModerationResult{Action::Block, 1.0f, kStageFastRules,
                                    QString::fromLatin1(kReasonBlocklist)};
        }
    }

    // Tokenize as views (split(' ', SkipEmptyParts) semantics) instead of
    // allocating a QString per token on every message.
    QVarLengthArray<QStringView, 32> tokens;
    for (qsizetype i = 0; i < trimmed.size();) {
        while (i < trimmed.size() && trimmed.at(i) == QLatin1Char(' ')) {
            ++i;
        }
        if (i >= trimmed.size()) {
            break;
        }
        const qsizetype start = i;
        while (i < trimmed.size() && trimmed.at(i) != QLatin1Char(' ')) {
            ++i;
        }
        tokens.append(trimmed.mid(start, i - start));
    }
    if (tokens.isEmpty()) {
        return ModerationResult{Action::Allow, 0.0f, kStageFastRules, QString::fromLatin1(kReasonEmpty)};
    }

    // URL floods: more than three URL placeholders is always a block.
    qsizetype urlCount = 0;
    for (const QStringView token : tokens) {
        if (token == QLatin1String("<URL>")) {
            ++urlCount;
        }
    }
    if (urlCount > 3) {
        return ModerationResult{Action::Block, 1.0f, kStageFastRules,
                                QString::fromLatin1(kReasonSpam)};
    }

    // Repeated-token floods: consecutive run length and overall token dominance.
    qsizetype maxRun = 1;
    qsizetype currentRun = 1;
    for (qsizetype i = 1; i < tokens.size(); ++i) {
        if (tokens.at(i) == tokens.at(i - 1)) {
            ++currentRun;
            maxRun = std::max(maxRun, currentRun);
        } else {
            currentRun = 1;
        }
    }

    qsizetype maxFrequency = 1;
    const qsizetype interestingTokenCount = std::min<qsizetype>(tokens.size(), 32);
    QHash<QStringView, qsizetype> counts;
    counts.reserve(static_cast<qsizetype>(interestingTokenCount));
    for (const QStringView token : tokens) {
        if (isPlaceholderToken(token) || token.size() < 2) {
            continue;
        }
        const qsizetype count = ++counts[token];
        maxFrequency = std::max(maxFrequency, count);
    }

    const qsizetype tokenCount = tokens.size();
    const bool floodBlock = maxRun >= kFloodBlockRun
                            || (tokenCount >= 8 && maxFrequency * 10 >= tokenCount * 6);
    if (floodBlock) {
        return ModerationResult{Action::Block, 1.0f, kStageFastRules,
                                QString::fromLatin1(kReasonSpam)};
    }

    const bool floodNudge = maxRun >= kFloodNudgeRun || maxFrequency >= kFloodNudgeRun
                            || (tokenCount >= 6 && maxFrequency * 2 >= tokenCount);
    if (floodNudge) {
        return ModerationResult{Action::Nudge, 0.75f, kStageFastRules,
                                QString::fromLatin1(kReasonSpam)};
    }

    return std::nullopt;
}

} // namespace moodboost::chatguard

// SPDX-License-Identifier: GPL-3.0-or-later
#include "ai/PromptBuilder.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>

#include <algorithm>

namespace moodboost {

namespace {

int estimateTokens(const QString& text) {
    const qsizetype utf8Bytes = text.toUtf8().size();
    return static_cast<int>((utf8Bytes + 2) / 3) + 8;
}

/// Extracts the first balanced `open`..`close` span, ignoring brackets
/// inside JSON strings. Returns an empty string when no complete span
/// exists.
QString extractBalancedSpan(const QString& text, QChar open, QChar close) {
    const qsizetype start = text.indexOf(open);
    if (start < 0) {
        return {};
    }
    int depth = 0;
    bool inString = false;
    bool escaped = false;
    for (qsizetype i = start; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (inString) {
            if (escaped) {
                escaped = false;
            } else if (c == QLatin1Char('\\')) {
                escaped = true;
            } else if (c == QLatin1Char('"')) {
                inString = false;
            }
            continue;
        }
        if (c == QLatin1Char('"')) {
            inString = true;
        } else if (c == open) {
            ++depth;
        } else if (c == close && --depth == 0) {
            return text.mid(start, i - start + 1);
        }
    }
    return {};
}

/// Strict validation shared by every extraction path: 1..3 strings, each
/// 1..5 words of letters/digits (hyphen/apostrophe allowed inside a word),
/// at most 80 characters after whitespace simplification.
bool validateSuggestions(const QJsonArray& arr, QStringList& outSuggestions) {
    outSuggestions.clear();
    if (arr.isEmpty() || arr.size() > 3) {
        return false;
    }
    for (const QJsonValue& val : arr) {
        if (!val.isString()) {
            outSuggestions.clear();
            return false;
        }
        const QString s = val.toString().simplified();
        const QStringList words = s.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const bool wordsOk = !words.isEmpty() && words.size() <= 5
            && std::all_of(words.cbegin(), words.cend(), [](const QString& word) {
                   return std::all_of(word.cbegin(), word.cend(), [](QChar c) {
                       return c.isLetterOrNumber() || c == QLatin1Char('-')
                           || c == QLatin1Char('\'');
                   });
               });
        if (s.isEmpty() || s.size() > 80 || !wordsOk) {
            outSuggestions.clear();
            return false;
        }
        outSuggestions.append(s);
    }
    return !outSuggestions.isEmpty();
}

bool parseSuggestionArray(const QString& jsonText, QStringList& outSuggestions) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(jsonText.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) {
        return false;
    }
    return validateSuggestions(doc.array(), outSuggestions);
}

bool parseSuggestionObject(const QString& jsonText, QStringList& outSuggestions) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(jsonText.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return false;
    }
    const QJsonObject obj = doc.object();
    for (const auto key : {"queries", "suggestions", "searches", "results"}) {
        const QJsonValue value = obj.value(QLatin1String(key));
        if (value.isArray()) {
            return validateSuggestions(value.toArray(), outSuggestions);
        }
    }
    return false;
}

} // namespace

QString PromptBuilder::buildCompanionSystemPrompt(const QString& latestMoodLabel,
                                                  bool crisisMode) {
    QString sys = QStringLiteral(
        "You are Moodboost Companion, an offline, privacy-first AI wellness assistant. "
        "Keep replies warm, grounded, and brief (2 to 5 sentences). "
        "Never diagnose medical or mental health conditions, never prescribe or advise changing medication, "
        "and never claim to be human or a licensed therapist. "
        "Never use em dashes. Use commas, periods, or simple hyphens instead. "
        "Encourage reaching out to qualified professionals or trusted people for serious challenges.");

    if (!latestMoodLabel.trimmed().isEmpty()) {
        sys += QStringLiteral("\nUser's latest logged mood: ") + latestMoodLabel.trimmed() + QStringLiteral(".");
    }

    if (crisisMode) {
        sys += QStringLiteral(
            "\nIMPORTANT SAFETY NOTICE: Respond with calm empathy and brevity, do not probe deeply, "
            "and gently encourage contacting emergency services or the helplines shown in Support Resources immediately.");
    }
    return sys;
}

QString PromptBuilder::formatChatML(const QVector<ChatTurn>& turns,
                                    bool addGenerationPrompt) {
    QString out;
    for (const ChatTurn& t : turns) {
        out += QStringLiteral("<|im_start|>") + t.role + QStringLiteral("\n")
             + t.content + QStringLiteral("<|im_end|>\n");
    }
    if (addGenerationPrompt) {
        out += QStringLiteral("<|im_start|>assistant\n");
    }
    return out;
}

QString PromptBuilder::buildTrimmedCompanionPrompt(const QString& systemPrompt,
                                                   const QVector<AIMessage>& history,
                                                   const QString& latestUserMessage,
                                                   int maxContextTokens,
                                                   int reservedNewTokens) {
    const int budget = std::max(256, maxContextTokens - reservedNewTokens);
    const int baseCost = estimateTokens(systemPrompt) + estimateTokens(latestUserMessage) + 24;

    QVector<ChatTurn> keptHistory;
    int usedTokens = baseCost;

    // Walk newest-to-oldest so we drop the oldest chat turns first while keeping system prompt (§4.12)
    for (int i = history.size() - 1; i >= 0; --i) {
        const AIMessage& msg = history.at(i);
        const int turnCost = estimateTokens(msg.content);
        if (usedTokens + turnCost > budget) {
            break;
        }
        usedTokens += turnCost;
        keptHistory.prepend({msg.role, msg.content});
    }

    QVector<ChatTurn> allTurns;
    allTurns.reserve(keptHistory.size() + 2);
    allTurns.append({QStringLiteral("system"), systemPrompt});
    for (const ChatTurn& t : keptHistory) {
        allTurns.append(t);
    }
    allTurns.append({QStringLiteral("user"), latestUserMessage});
    return formatChatML(allTurns, true);
}

QString PromptBuilder::buildTrimmedCompanionPromptFromVector(const QString& systemPrompt,
                                                             const std::vector<AIMessage>& history,
                                                             const QString& latestUserMessage,
                                                             int maxContextTokens,
                                                             int reservedNewTokens) {
    const int budget = std::max(256, maxContextTokens - reservedNewTokens);
    const int baseCost = estimateTokens(systemPrompt) + estimateTokens(latestUserMessage) + 24;

    QVector<ChatTurn> keptHistory;
    int usedTokens = baseCost;
    for (int i = static_cast<int>(history.size()) - 1; i >= 0; --i) {
        const AIMessage& msg = history[static_cast<std::size_t>(i)];
        const int turnCost = estimateTokens(msg.content);
        if (usedTokens + turnCost > budget) {
            break;
        }
        usedTokens += turnCost;
        keptHistory.prepend({msg.role, msg.content});
    }

    QVector<ChatTurn> allTurns;
    allTurns.reserve(keptHistory.size() + 2);
    allTurns.append({QStringLiteral("system"), systemPrompt});
    for (const ChatTurn& t : keptHistory) {
        allTurns.append(t);
    }
    allTurns.append({QStringLiteral("user"), latestUserMessage});
    return formatChatML(allTurns, true);
}

QString PromptBuilder::buildAffirmationPrompt(const QString& moodLabel,
                                              const QStringList& avoidAffirmations,
                                              int variation) {
    static const QStringList kFocuses = {
        QStringLiteral("self-compassion"),
        QStringLiteral("patience with yourself"),
        QStringLiteral("one small next step"),
        QStringLiteral("rest and replenishment"),
        QStringLiteral("steady breathing and calm"),
        QStringLiteral("courage to begin again"),
        QStringLiteral("acceptance of mixed feelings"),
        QStringLiteral("gentle boundaries"),
        QStringLiteral("trusting your progress"),
        QStringLiteral("staying grounded in the present"),
        QStringLiteral("kindness toward your body"),
        QStringLiteral("hope without pressure")
    };
    const int focusIndex = ((variation % kFocuses.size()) + kFocuses.size()) % kFocuses.size();
    const QString focus = kFocuses.at(focusIndex);

    const QString sys = QStringLiteral(
        "Write one short, grounded, non-clinical daily affirmation (1 sentence, under 25 words, no quotation marks). "
        "Use fresh, specific wording, vary the opening and sentence structure, and avoid generic clichés. "
        "Do not repeat or closely paraphrase recent affirmations supplied in the user message. "
        "Never use em dashes.");
    QString user = moodLabel.trimmed().isEmpty()
        ? QStringLiteral("Write a gentle daily affirmation for today.")
        : QStringLiteral("Write a gentle affirmation for someone feeling %1.").arg(moodLabel.trimmed());
    user += QStringLiteral(" Focus on: %1.").arg(focus);

    const qsizetype start = std::max<qsizetype>(0, avoidAffirmations.size() - 5);
    QStringList recent;
    for (qsizetype i = start; i < avoidAffirmations.size(); ++i) {
        const QString line = avoidAffirmations.at(i).trimmed();
        if (!line.isEmpty()) {
            recent.append(line);
        }
    }
    if (!recent.isEmpty()) {
        user += QStringLiteral("\nWrite something clearly different from these recent affirmations:\n");
        for (const QString& line : recent) {
            user += QStringLiteral("- ") + line + QLatin1Char('\n');
        }
    }
    return formatChatML({{QStringLiteral("system"), sys}, {QStringLiteral("user"), user}}, true);
}

QString PromptBuilder::buildReflectionPrompt(const QString& entryText, const QString& contextKind) {
    const QString sys = QStringLiteral(
        "You are a warm, non-clinical wellness reflection helper. "
        "Offer 2 to 4 supportive, gentle sentences reflecting on the user's note. "
        "Never use em dashes. "
        "Do not diagnose, give medical advice, or claim to be human.");
    const QString user = QStringLiteral("Please share a brief, supportive reflection on my %1 entry:\n%2")
                             .arg(contextKind, entryText.trimmed());
    return formatChatML({{QStringLiteral("system"), sys}, {QStringLiteral("user"), user}}, true);
}

QString PromptBuilder::buildSearchSuggestionsPrompt(const QString& moodCategory) {
    // Object shape with a single concrete one-shot example: small models
    // follow {"suggestions": [...]} more reliably than a bare array, and
    // the parser accepts both. Example phrases are category-neutral and
    // the prompt forbids copying them (anti-echo).
    const QString sys = QStringLiteral(
        "Return only valid JSON matching this exact format: "
        "{\"suggestions\": [\"gentle stretching\", \"morning light\", \"quiet focus\"]}. "
        "The \"suggestions\" JSON array must contain 3 short wellness audio/video search phrases "
        "(2 to 4 words each, plain letters and spaces) for the user's category. "
        "Do not copy the example phrases. "
        "No explanation, no markdown, no code fences.");
    const QString cat = moodCategory.trimmed().isEmpty() ? QStringLiteral("Mindfulness") : moodCategory.trimmed();
    const QString user = QStringLiteral("Suggest 3 calming public-domain media search phrases for category: %1").arg(cat);
    return formatChatML({{QStringLiteral("system"), sys}, {QStringLiteral("user"), user}}, true);
}

QString PromptBuilder::sanitizeModelOutput(const QString& text)
{
    if (!text.contains(QChar(0x2014)) && !text.contains(QChar(0x2015))) {
        return text;
    }

    QString out = text;
    // Keep leading dash markers as ordinary list hyphens.
    static const QRegularExpression kLeadingDash(
        QStringLiteral("(?m)^([ \\t]*)[\\x{2014}\\x{2015}]+[ \\t]*"));
    out.replace(kLeadingDash, QStringLiteral("\\1- "));

    // In prose, em dashes usually join clauses; a comma reads naturally.
    static const QRegularExpression kDashRun(
        QStringLiteral("[ \\t]*[\\x{2014}\\x{2015}]+[ \\t]*"));
    out.replace(kDashRun, QStringLiteral(", "));

    static const QRegularExpression kSpaceBeforeComma(QStringLiteral("[ \\t]+,"));
    out.replace(kSpaceBeforeComma, QStringLiteral(","));
    static const QRegularExpression kPunctBeforeComma(QStringLiteral("([.!?;:,])\\s*,\\s*"));
    out.replace(kPunctBeforeComma, QStringLiteral("\\1 "));
    static const QRegularExpression kRepeatedComma(QStringLiteral(",\\s*,"));
    while (out.contains(kRepeatedComma)) {
        out.replace(kRepeatedComma, QStringLiteral(","));
    }
    static const QRegularExpression kTrailingComma(QStringLiteral(",[ \\t]*$"));
    out.replace(kTrailingComma, QString());
    return out;
}

bool PromptBuilder::parseSearchSuggestionsJson(const QString& jsonText, QStringList& outSuggestions) {
    outSuggestions.clear();
    const QString stripped = jsonText.trimmed();
    // Prompted object shape first, then the bare array: either valid shape
    // is accepted immediately, so wrapped-but-valid output never retries.
    if (parseSuggestionObject(stripped, outSuggestions)) {
        return true;
    }
    if (parseSuggestionArray(stripped, outSuggestions)) {
        return true;
    }
    // Lenient extraction: the model may wrap the JSON in prose or code
    // fences. Recover the first complete [...] span, then the first
    // complete {...} span, and strictly validate whichever parses.
    const QString arraySpan = extractBalancedSpan(stripped, QLatin1Char('['), QLatin1Char(']'));
    if (!arraySpan.isEmpty() && arraySpan != stripped
        && parseSuggestionArray(arraySpan, outSuggestions)) {
        return true;
    }
    const QString objectSpan = extractBalancedSpan(stripped, QLatin1Char('{'), QLatin1Char('}'));
    if (!objectSpan.isEmpty() && parseSuggestionObject(objectSpan, outSuggestions)) {
        return true;
    }
    outSuggestions.clear();
    return false;
}

} // namespace moodboost

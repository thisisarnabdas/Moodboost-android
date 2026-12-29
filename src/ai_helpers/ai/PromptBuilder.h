// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/Types.h"

#include <QString>
#include <QStringList>
#include <QVector>

#include <vector>

namespace moodboost {

class PromptBuilder {
public:
    struct ChatTurn {
        QString role; // "system", "user", "assistant"
        QString content;
    };

    /// Single companion model, ChatML format (manifest prompt_style
    /// "chatml"). No prompt-style selection exists.

    /// Builds system prompt following §4.12 safety & persona rules, with an
    /// optional latest mood label (never journal notes) and an optional
    /// crisis-care instruction when `crisisMode` is true.
    static QString buildCompanionSystemPrompt(const QString& latestMoodLabel = QString(),
                                              bool crisisMode = false);

    /// Formats messages using ChatML (`<|im_start|>role\ncontent<|im_end|>\n`),
    /// matching the model tokenizer chat template exactly. The generation
    /// prompt is `<|im_start|>assistant\n`.
    static QString formatChatML(const QVector<ChatTurn>& turns,
                                bool addGenerationPrompt = true);

    /// Trims oldest user/assistant turns so the estimated token count fits
    /// `maxContextTokens` while ALWAYS preserving the system & safety
    /// prompt (§4.12).
    static QString buildTrimmedCompanionPrompt(const QString& systemPrompt,
                                               const QVector<AIMessage>& history,
                                               const QString& latestUserMessage,
                                               int maxContextTokens = 2048,
                                               int reservedNewTokens = 400);

    /// STL-container variant used by the App.Companion module.
    static QString buildTrimmedCompanionPromptFromVector(const QString& systemPrompt,
                                                         const std::vector<AIMessage>& history,
                                                         const QString& latestUserMessage,
                                                         int maxContextTokens = 2048,
                                                         int reservedNewTokens = 400);

    static QString buildAffirmationPrompt(const QString& moodLabel,
                                          const QStringList& avoidAffirmations = {},
                                          int variation = 0);
    static QString buildReflectionPrompt(const QString& entryText, const QString& contextKind);
    static QString buildSearchSuggestionsPrompt(const QString& moodCategory);

    /// Removes em-dash punctuation from model-generated text so replies use
    /// plain commas, periods, or ordinary hyphens instead.
    static QString sanitizeModelOutput(const QString& text);

    /// Accepts the prompted {"suggestions": [...]} object and a bare JSON
    /// array, leniently extracting the first JSON array/object span from
    /// raw model output (tolerating surrounding prose or code fences),
    /// then strictly validates it as 1..3 short search strings. Returns
    /// false only on true parse/validation failure (the retry trigger).
    static bool parseSearchSuggestionsJson(const QString& jsonText, QStringList& outSuggestions);
};

} // namespace moodboost

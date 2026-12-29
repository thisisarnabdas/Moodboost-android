// SPDX-License-Identifier: GPL-3.0-or-later
#include "ai/AIService.h"
#include "ai/EnglishGate.h"
#include "ai/ModelManager.h"

#include "CompanionModelManager.h"

#include <QMetaObject>
#include <QThread>

namespace moodboost {

AIService::AIService(ModelManager* modelManager, QObject* parent)
    : QObject(parent)
    , m_modelManager(modelManager)
    , m_manager(&companion::CompanionModelManager::instance()) {
    // Shared single engine/model with companion chat; the manager owns the
    // worker thread, scheduling lanes and idle unload.
    if (m_modelManager != nullptr) {
        m_manager->configure(m_modelManager->modelDirectory(),
                             m_modelManager->isModelInstalled());
    }
    connect(m_manager, &companion::CompanionModelManager::partialText,
            this, &AIService::onManagerPartialText);
    connect(m_manager, &companion::CompanionModelManager::completed,
            this, &AIService::onManagerCompleted);
    connect(m_manager, &companion::CompanionModelManager::failed,
            this, &AIService::onManagerFailed);
}

AIService::~AIService() {
    // Cancel only this service's job; the shared model stays available to
    // companion chat (the manager unloads it on idle/lock/disable).
    cancelCurrent();
}

void AIService::setEnabled(bool enabled) {
    m_enabled = enabled;
    if (!enabled) {
        cancelAndClearMemory();
    }
}

bool AIService::isModelReadyOnDisk() const {
    return m_modelManager != nullptr && m_modelManager->isModelInstalled();
}

quint64 AIService::nextRequestId() {
    return m_nextId++;
}

void AIService::dispatchToWorker(quint64 reqId,
                                 TaskKind kind,
                                 const QString& prompt,
                                 bool userCrisis) {
    if (!m_enabled || !isModelReadyOnDisk()) {
        // Emit asynchronously so caller can store returned `reqId` before receiving `requestFailed`.
        QMetaObject::invokeMethod(this, [this, reqId]() {
            emit requestFailed(reqId, QStringLiteral("Local AI model is not enabled or not downloaded yet."));
        }, Qt::QueuedConnection);
        return;
    }

    // A newer request from this service supersedes its previous job
    // (running, waiting or parked behind a chat): drop it so the helper
    // lane's latest-wins slot always holds the relevant request.
    if (m_activeManagerJobId != 0) {
        m_manager->cancel(m_activeManagerJobId);
        m_activeManagerJobId = 0;
    }
    m_activeRequestId = reqId;
    m_activeKind = kind;
    m_activeUserCrisis = userCrisis;

    // Chat is the manager's high lane; every helper task is low lane.
    // All features share one sampler (temperature 0.8); presets differ
    // only in token budget, so switching features never reloads.
    const bool isChat = kind == TaskKind::Chat;
    companion::GenerationParams params = companion::GenerationParams::helper(60);
    if (isChat) {
        params = companion::GenerationParams::chat();
    } else if (kind == TaskKind::SearchSuggestions) {
        params = companion::GenerationParams::suggestions();
    } else if (kind == TaskKind::Reflection) {
        params = companion::GenerationParams::helper(150);
    }
    m_activeManagerJobId = m_manager->submit(
        isChat ? companion::CompanionModelManager::Lane::Chat
               : companion::CompanionModelManager::Lane::Helper,
        prompt, params);
}

quint64 AIService::sendChatMessage(const QVector<AIMessage>& history,
                                   const QString& userMessage,
                                   const QString& latestMoodLabel,
                                   bool userCrisis) {
    const quint64 reqId = nextRequestId();

    if (!EnglishGate::isEnglish(userMessage)) {
        // English-only companion: model does not run. Crisis input (any
        // language) still gets the safety response.
        // Crisis wording is the caller's fixed response; here the gate
        // only guarantees the model never runs on non-English input.
        const QString notice = PromptBuilder::sanitizeModelOutput(
                                   EnglishGate::englishOnlyNotice())
                                   .trimmed();
        QMetaObject::invokeMethod(this, [this, reqId, notice, userCrisis]() {
            emit chatFinished(reqId, notice, userCrisis, false);
        }, Qt::QueuedConnection);
        return reqId;
    }
    const QString sysPrompt = PromptBuilder::buildCompanionSystemPrompt(
        latestMoodLabel, userCrisis);
    const QString fullPrompt = PromptBuilder::buildTrimmedCompanionPrompt(
        sysPrompt, history, userMessage, 2048, 400); // Android context

    dispatchToWorker(reqId, TaskKind::Chat, fullPrompt, userCrisis);
    return reqId;
}

quint64 AIService::requestAffirmation(const QString& moodLabel) {
    const quint64 reqId = nextRequestId();
    const QString prompt = PromptBuilder::buildAffirmationPrompt(
        moodLabel, m_recentAffirmations, m_affirmationVariation++);
    dispatchToWorker(reqId, TaskKind::Affirmation, prompt, false);
    return reqId;
}

quint64 AIService::requestReflection(const QString& noteText, const QString& entryKind,
                                     bool userCrisis) {
    const quint64 reqId = nextRequestId();
    if (!EnglishGate::isEnglish(noteText)) {
        const QString notice = PromptBuilder::sanitizeModelOutput(
                                   EnglishGate::englishOnlyNotice())
                                   .trimmed();
        QMetaObject::invokeMethod(this, [this, reqId, notice, userCrisis]() {
            emit reflectionFinished(reqId, notice, userCrisis);
        }, Qt::QueuedConnection);
        return reqId;
    }
    const QString prompt = PromptBuilder::buildReflectionPrompt(noteText, entryKind);
    dispatchToWorker(reqId, TaskKind::Reflection, prompt, userCrisis);
    return reqId;
}

quint64 AIService::requestSearchSuggestions(const QString& moodCategory) {
    const quint64 reqId = nextRequestId();
    m_searchPrompt = PromptBuilder::buildSearchSuggestionsPrompt(moodCategory);
    m_searchRetried = false;
    dispatchToWorker(reqId, TaskKind::SearchSuggestions, m_searchPrompt, false);
    return reqId;
}

QString AIService::searchSuggestionsRetryPrompt() const {
    // Same conversation, one extra user turn before the generation prompt
    // insisting on the exact JSON shape.
    QString prompt = m_searchPrompt;
    const QString generationPrompt = QStringLiteral("<|im_start|>assistant\n");
    const qsizetype insertAt = prompt.lastIndexOf(generationPrompt);
    const QString reminder = QStringLiteral(
        "<|im_start|>user\n"
        "Return only valid JSON matching this exact format: "
        "{\"suggestions\": [\"gentle stretching\", \"morning light\", \"quiet focus\"]}. "
        "Use new phrases for the category, do not copy the example. "
        "No other text, no markdown.<|im_end|>\n");
    if (insertAt >= 0) {
        prompt.insert(insertAt, reminder);
    }
    return prompt;
}

void AIService::cancelCurrent() {
    if (m_activeManagerJobId != 0) {
        m_manager->cancel(m_activeManagerJobId);
        m_activeManagerJobId = 0;
    }
    m_activeRequestId = 0;
    m_searchRetried = true; // a cancelled request must never retry
}

void AIService::cancelAndClearMemory() {
    m_activeRequestId = 0;
    m_activeManagerJobId = 0;
    m_searchRetried = true;
    m_searchPrompt.clear();
    m_recentAffirmations.clear();
    m_affirmationVariation = 0;
    // One shared model: unloading clears it for every feature.
    m_manager->unload();
}

void AIService::onManagerPartialText(quint64 jobId, const QString& rawGenerated) {
    if (jobId != m_activeManagerJobId) {
        return;
    }
    const quint64 requestId = m_activeRequestId;
    const QString visible = PromptBuilder::sanitizeModelOutput(rawGenerated).trimmed();
    if (!visible.isEmpty()) {
        emit tokenReceived(requestId, visible);
    }
}

void AIService::onManagerCompleted(quint64 jobId, const QString& rawGenerated, bool cancelled) {
    if (jobId != m_activeManagerJobId) {
        return;
    }
    const quint64 requestId = m_activeRequestId;
    m_activeRequestId = 0;
    m_activeManagerJobId = 0;

    if (cancelled) {
        return;
    }

    // Output safety filtering is the caller's job on Android (see header);
    // only em-dash sanitising happens here, exactly as desktop's second step.
    const QString filteredText = PromptBuilder::sanitizeModelOutput(rawGenerated).trimmed();
    const bool anyCrisis = m_activeUserCrisis;
    const bool outputBlocked = filteredText.isEmpty();

    switch (m_activeKind) {
    case TaskKind::Chat:
        emit chatFinished(requestId, filteredText, anyCrisis, outputBlocked);
        break;
    case TaskKind::Affirmation:
        if (outputBlocked || anyCrisis) {
            emit requestFailed(requestId, QStringLiteral("AI affirmation was empty."));
        } else {
            m_recentAffirmations.append(filteredText);
            while (m_recentAffirmations.size() > 6) {
                m_recentAffirmations.removeFirst();
            }
            emit affirmationFinished(requestId, filteredText);
        }
        break;
    case TaskKind::Reflection:
        emit reflectionFinished(requestId, filteredText, anyCrisis);
        break;
    case TaskKind::SearchSuggestions: {
        QStringList queries;
        if (!anyCrisis
            && PromptBuilder::parseSearchSuggestionsJson(rawGenerated, queries)) {
            emit searchSuggestionsFinished(requestId, queries);
        } else if (!anyCrisis && !m_searchRetried
                   && !m_searchPrompt.isEmpty()) {
            // Wrapped-but-valid JSON already parsed above and never reaches
            // here. True parse failure: one silent retry with a stricter
            // reminder, then the usual failure message.
            m_searchRetried = true;
            dispatchToWorker(requestId, TaskKind::SearchSuggestions,
                             searchSuggestionsRetryPrompt(), false);
        } else {
            emit requestFailed(requestId,
                               QStringLiteral("Search suggestions output failed validation."));
        }
        break;
    }
    }
}

void AIService::onManagerFailed(quint64 jobId, const QString& errorMessage) {
    if (jobId != m_activeManagerJobId) {
        return;
    }
    const quint64 requestId = m_activeRequestId;
    m_activeRequestId = 0;
    m_activeManagerJobId = 0;
    emit requestFailed(requestId, errorMessage);
}

} // namespace moodboost

#include "AIService.moc"

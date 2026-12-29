// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ai/PromptBuilder.h"
#include "core/Types.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <cstdint>

namespace moodboost {

class ModelManager;

namespace companion {
class CompanionModelManager;
}

/// Helper-task AI service (affirmation, reflection, search suggestions).
/// Inference runs on the shared CompanionModelManager: the same single
/// engine/model instance as companion chat, scheduled in the low-priority
/// helper lane (chat interrupts helpers; the manager re-runs them after).
/// There is a single companion model; no profile selection exists.
///
/// Android adaptation: unlike desktop, this service owns no SafetyFilter.
/// Crisis detection (any language) and model-output filtering stay with
/// the caller (AppController's deterministic pipeline), which must run
/// before any request here. The English gate below is defence in depth
/// for the model only; it never replaces the caller's crisis handling.
class AIService : public QObject {
    Q_OBJECT

public:
    enum class TaskKind {
        Chat,
        Affirmation,
        Reflection,
        SearchSuggestions
    };

    explicit AIService(ModelManager* modelManager, QObject* parent = nullptr);
    ~AIService() override;

    void setEnabled(bool enabled);
    bool isEnabled() const noexcept { return m_enabled; }

    bool isModelReadyOnDisk() const;
    bool isBusy() const noexcept { return m_activeRequestId != 0; }

    /// Queues a Companion chat generation (max 400 new tokens, streaming
    /// tokens via `tokenReceived`). `userCrisis` is the caller's crisis
    /// verdict (already handled by the caller); it only selects the
    /// crisis-care system prompt / notice wording here.
    quint64 sendChatMessage(const QVector<AIMessage>& history,
                            const QString& userMessage,
                            const QString& latestMoodLabel,
                            bool userCrisis = false);

    /// Queues a short fresh affirmation request (max 60 tokens).
    quint64 requestAffirmation(const QString& moodLabel);

    /// Queues a 2-4 sentence supportive reflection on a mood or gratitude
    /// note (max 150 tokens). `userCrisis` as in sendChatMessage().
    quint64 requestReflection(const QString& noteText, const QString& entryKind,
                              bool userCrisis = false);

    /// Queues a request returning 1-3 short wellness search queries. The
    /// prompt asks for a {"suggestions": [...]} JSON object; output is
    /// leniently extracted (bare array and wrapped
    /// shapes also accepted), strictly validated, and retried at most once
    /// on true parse failure.
    quint64 requestSearchSuggestions(const QString& moodCategory);

    /// Cancels this service's current job in the shared manager.
    void cancelCurrent();

    /// Cancels all shared-manager jobs and unloads the one model
    /// (vault lock / AI disabled).
    void cancelAndClearMemory();

signals:
    void tokenReceived(quint64 requestId, const QString& visibleTextSoFar);
    void chatFinished(quint64 requestId, const QString& finalReply, bool crisisDetected, bool outputBlocked);
    void affirmationFinished(quint64 requestId, const QString& affirmationText);
    void reflectionFinished(quint64 requestId, const QString& reflectionText, bool crisisDetected);
    void searchSuggestionsFinished(quint64 requestId, const QStringList& queries);
    void requestFailed(quint64 requestId, const QString& errorMessage);

private slots:
    void onManagerPartialText(quint64 jobId, const QString& rawGenerated);
    void onManagerCompleted(quint64 jobId, const QString& rawGenerated, bool cancelled);
    void onManagerFailed(quint64 jobId, const QString& errorMessage);

private:
    quint64 nextRequestId();
    void dispatchToWorker(quint64 reqId, TaskKind kind, const QString& prompt, bool userCrisis);
    [[nodiscard]] QString searchSuggestionsRetryPrompt() const;

    ModelManager* m_modelManager = nullptr;
    companion::CompanionModelManager* m_manager = nullptr;

    bool m_enabled = false;
    quint64 m_nextId = 1;
    quint64 m_activeRequestId = 0;
    quint64 m_activeManagerJobId = 0;
    TaskKind m_activeKind = TaskKind::Chat;
    bool m_activeUserCrisis = false;
    // Search-suggestions single-retry state, keyed to the active request.
    QString m_searchPrompt;
    bool m_searchRetried = false;
    // Recent in-memory affirmations steer the prompt away from repeats on Refresh.
    QStringList m_recentAffirmations;
    int m_affirmationVariation = 0;
};

} // namespace moodboost

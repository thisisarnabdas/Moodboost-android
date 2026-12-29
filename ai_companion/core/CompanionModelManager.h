// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "CompanionEngine.h"

#include <QObject>
#include <QString>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <deque>
#include <memory>
#include <optional>

namespace moodboost::companion {

/// Private shared owner of the single on-device model instance.
///
/// Before this manager, AiCompanion (chat) and AIService (affirmation,
/// reflection, search suggestions) each created their own CompanionEngine
/// on their own worker thread, so using both features loaded the model
/// twice (~2x resident memory) and the two engines could decode
/// concurrently. The manager is the one process-wide owner: one backend,
/// one worker thread, one loaded model, shared download-state tracking and
/// idle unload. UIs stay decoupled: AiCompanion keeps the download gate,
/// AIService keeps its task signals; both submit jobs here and filter the
/// broadcast results by the job id they were given. Nothing here is exposed
/// to QML and no model details leave C++.
///
/// Scheduling (all manager state lives on the thread that owns the manager,
/// the GUI/main thread in the app; submit/cancel must be called there):
///  - Lane::Chat is high priority, front-of-line. Lane::Helper is low.
///  - A chat submitted while a helper is decoding interrupts it immediately
///    (the backend polls the active-request atomic per token). The
///    interrupted helper is parked and re-run after the chat finishes,
///    unless it was superseded by a newer helper, cancelled by its owner,
///    or the model was unloaded/locked meanwhile (then it completes as
///    cancelled and is dropped). Re-runs are capped so repeated chats
///    cannot starve/replay a helper forever.
///  - Helpers have a single waiting slot, latest-wins: a newer waiting
///    helper discards the older waiting one (completed as cancelled).
///    A running helper is only interrupted by chat, never by another helper.
///  - Chat jobs queue FIFO ahead of any waiting helper.
///  - On a lane switch the backend's active state is reset before the next
///    generation (KV/history cleared; the engine also resets around every
///    request and never reuses KV), so no prompt state leaks between
///    features. Chat history lives in AiCompanion's session storage and is
///    re-fed inside each chat prompt. Back-to-back chat reuses the warm
///    loaded model with no reload.
///
/// Idle unload: after the last job finishes, the model unloads after
/// kDesktopIdleUnloadMs on desktop / config::kInactivityUnloadMs on mobile
/// (the previous per-engine timers: AIService 10 min everywhere, AiCompanion
/// 3 min mobile-only; now one timer for the one model). Android inherits
/// this structure unchanged; only the interval is platform-selected.
class CompanionModelManager : public QObject {
    Q_OBJECT

public:
    enum class Lane {
        Chat,   ///< high priority, front-of-line, interrupts helpers
        Helper, ///< low priority, single latest-wins waiting slot
    };

    /// Download/install state tracked centrally so every feature agrees on
    /// whether the model can run. AiCompanion (download gate owner) reports
    /// transitions; AIService reports the installed predicate at startup.
    enum class DownloadState {
        Unknown,
        NotInstalled,
        Downloading,
        Installed,
    };

    static constexpr int kDesktopIdleUnloadMs = 10 * 60 * 1000;
    static constexpr int kMaxHelperReruns = 3;

    /// The one process-wide manager (production).
    static CompanionModelManager& instance();

    /// Test constructor: inject a fake backend (no model files needed).
    /// The manager takes ownership and moves it to its worker thread.
    explicit CompanionModelManager(std::unique_ptr<CompanionBackend> backend,
                                   QObject* parent = nullptr);
    ~CompanionModelManager() override;

    CompanionModelManager(const CompanionModelManager&) = delete;
    CompanionModelManager& operator=(const CompanionModelManager&) = delete;

    /// Point the manager at a model folder and report the installed
    /// predicate. Same folder: only ever upgrades state towards Installed
    /// (a concurrent download is never clobbered). Different folder (tests
    /// with a temporary storage dir): cancels all jobs and recreates the
    /// backend/thread for the new folder.
    void configure(const QString& modelDir, bool installed);
    void setDownloadState(DownloadState state);
    [[nodiscard]] DownloadState downloadState() const noexcept { return m_downloadState; }
    [[nodiscard]] bool isModelInstalled() const noexcept
    {
        return m_downloadState == DownloadState::Installed;
    }
    [[nodiscard]] int contextSize() const noexcept { return CompanionEngine::kContextSize; }
    [[nodiscard]] bool isBusy() const noexcept { return m_running.has_value(); }

    /// Queue a generation. Returns a manager job id (>0); results arrive via
    /// partialText/completed/failed with that id. When the model is not
    /// installed the job fails asynchronously with a generic message.
    quint64 submit(Lane lane, const QString& prompt, const GenerationParams& params);

    /// Cancel one job: a running job stops at the next token, a waiting or
    /// parked job is dropped. Either way it completes exactly once with
    /// cancelled=true (unless it already completed).
    void cancel(quint64 jobId);

    /// Cancel every job (all complete as cancelled) and unload the model.
    /// Vault lock / AI disabled / app suspend. The unload itself is queued
    /// behind any in-flight generation on the worker thread, which the
    /// cancellation stops at the next token.
    void unload();

    /// unload() plus block until the worker has released the model, so the
    /// caller may delete the model files (Windows file locks). Safe when
    /// nothing is loaded. Must not be called from the worker thread.
    void unloadBlocking();

    // Test hooks.
    [[nodiscard]] int engineInstanceCountForTesting() const noexcept
    {
        return m_backend != nullptr ? 1 : 0;
    }
    [[nodiscard]] int totalEnginesCreatedForTesting() const noexcept
    {
        return m_totalEnginesCreated;
    }
    void setIdleUnloadMsForTesting(int ms);

signals:
    void partialText(quint64 jobId, const QString& rawGenerated);
    void completed(quint64 jobId, const QString& rawGenerated, bool cancelled);
    void failed(quint64 jobId, const QString& genericMessage);
    void downloadStateChanged(DownloadState state);
    void modelUnloaded();
    void modelLoaded();

private:
    struct Job {
        quint64 id = 0;
        Lane lane = Lane::Helper;
        QString prompt;
        GenerationParams params;
        int reruns = 0;
        bool preempted = false;   ///< interrupted by chat; park + re-run
        bool cancelRequested = false;
    };

    CompanionModelManager();
    void ensureBackend();
    void teardownBackend();
    void startNextIfIdle();
    void startJob(Job job);
    void finishRunning(const QString& text, bool cancelled, bool failed,
                       const QString& errorMessage);
    void dropWaitingHelper();
    void restartIdleTimerIfIdle();
    [[nodiscard]] bool hasWaitingWork() const noexcept
    {
        return !m_waitingChat.empty() || m_waitingHelper.has_value();
    }

    QString m_modelDir;
    DownloadState m_downloadState = DownloadState::Unknown;
    bool m_injectedBackend = false;

    QThread m_workerThread;
    CompanionBackend* m_backend = nullptr;
    int m_totalEnginesCreated = 0;
    std::atomic<quint64> m_activeRequestId{0};

    QTimer m_idleTimer;
    quint64 m_nextJobId = 1;
    std::optional<Job> m_running;
    std::deque<Job> m_waitingChat;
    std::optional<Job> m_waitingHelper;
    std::optional<Lane> m_lastLane;
};

} // namespace moodboost::companion

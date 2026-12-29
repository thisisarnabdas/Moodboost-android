// SPDX-License-Identifier: GPL-3.0-or-later
#include "CompanionModelManager.h"

#include "CompanionConfig.h"

#include <QMetaObject>

#include <utility>

namespace moodboost::companion {

namespace {

constexpr bool kIsMobile =
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    true;
#else
    false;
#endif

int defaultIdleUnloadMs() noexcept
{
    return kIsMobile ? config::kInactivityUnloadMs
                     : CompanionModelManager::kDesktopIdleUnloadMs;
}

} // namespace

CompanionModelManager& CompanionModelManager::instance()
{
    static CompanionModelManager manager;
    return manager;
}

CompanionModelManager::CompanionModelManager()
{
    m_idleTimer.setSingleShot(true);
    m_idleTimer.setTimerType(Qt::VeryCoarseTimer);
    m_idleTimer.setInterval(defaultIdleUnloadMs());
    connect(&m_idleTimer, &QTimer::timeout, this, [this] {
        if (!m_running.has_value() && !hasWaitingWork() && m_backend != nullptr) {
            QMetaObject::invokeMethod(m_backend, &CompanionBackend::unloadModel,
                                      Qt::QueuedConnection);
        }
    });
}

CompanionModelManager::CompanionModelManager(std::unique_ptr<CompanionBackend> backend,
                                             QObject* parent)
    : QObject(parent)
    , m_injectedBackend(true)
{
    m_idleTimer.setSingleShot(true);
    m_idleTimer.setTimerType(Qt::VeryCoarseTimer);
    m_idleTimer.setInterval(defaultIdleUnloadMs());
    connect(&m_idleTimer, &QTimer::timeout, this, [this] {
        if (!m_running.has_value() && !hasWaitingWork() && m_backend != nullptr) {
            QMetaObject::invokeMethod(m_backend, &CompanionBackend::unloadModel,
                                      Qt::QueuedConnection);
        }
    });
    m_downloadState = DownloadState::Installed;
    m_backend = backend.release();
    ++m_totalEnginesCreated;
    ensureBackend();
}

CompanionModelManager::~CompanionModelManager()
{
    m_idleTimer.stop();
    m_activeRequestId.store(0);
    teardownBackend();
}

void CompanionModelManager::ensureBackend()
{
    if (m_backend == nullptr) {
        if (m_injectedBackend) {
            return; // tests always inject; never create a real engine
        }
        m_backend = new CompanionEngine(m_modelDir);
        ++m_totalEnginesCreated;
    }
    if (m_backend->thread() != &m_workerThread) {
        m_backend->setActiveRequest(&m_activeRequestId);
        m_backend->moveToThread(&m_workerThread);
        connect(m_backend, &CompanionBackend::partialText, this,
                [this](quint64 jobId, const QString& text) {
                    if (m_running.has_value() && m_running->id == jobId) {
                        emit partialText(jobId, text);
                    }
                });
        connect(m_backend, &CompanionBackend::completed, this,
                [this](quint64 jobId, const QString& text, bool cancelled) {
                    if (m_running.has_value() && m_running->id == jobId) {
                        finishRunning(text, cancelled, false, QString());
                    }
                });
        connect(m_backend, &CompanionBackend::failed, this,
                [this](quint64 jobId, const QString& message) {
                    if (m_running.has_value() && m_running->id == jobId) {
                        finishRunning(QString(), false, true, message);
                    }
                });
        connect(m_backend, &CompanionBackend::modelUnloaded, this,
                &CompanionModelManager::modelUnloaded);
        connect(m_backend, &CompanionBackend::modelLoaded, this,
                &CompanionModelManager::modelLoaded);
    }
    if (!m_workerThread.isRunning()) {
        m_workerThread.start();
    }
}

void CompanionModelManager::teardownBackend()
{
    if (m_backend == nullptr) {
        return;
    }
    m_activeRequestId.store(0);
    if (m_workerThread.isRunning()) {
        // Queued ahead of the quit, so the worker unloads (after any
        // cancelled generation stops) before its event loop exits.
        QMetaObject::invokeMethod(m_backend, &CompanionBackend::unloadModel,
                                  Qt::QueuedConnection);
        m_workerThread.quit();
        m_workerThread.wait();
    }
    // The worker thread has finished (or never ran): no concurrent access
    // remains, so the backend is deleted directly. (deleteLater on thread
    // finished would leave this pointer dangling once the deferred delete
    // is processed during thread teardown.)
    delete m_backend;
    m_backend = nullptr;
}

void CompanionModelManager::configure(const QString& modelDir, bool installed)
{
    if (m_injectedBackend) {
        return;
    }
    if (modelDir != m_modelDir) {
        // New folder (temporary test storage, or first configure): drop any
        // jobs/backend bound to the old folder so the one engine always
        // serves the current folder.
        unload();
        teardownBackend();
        m_modelDir = modelDir;
        m_lastLane.reset();
        setDownloadState(installed ? DownloadState::Installed
                                   : DownloadState::NotInstalled);
        return;
    }
    if (installed && m_downloadState != DownloadState::Installed) {
        setDownloadState(DownloadState::Installed);
    } else if (!installed && (m_downloadState == DownloadState::Unknown
                               || m_downloadState == DownloadState::Installed)) {
        // Never clobber an in-progress download reported by the gate.
        setDownloadState(DownloadState::NotInstalled);
    }
}

void CompanionModelManager::setDownloadState(DownloadState state)
{
    if (m_downloadState == state) {
        return;
    }
    m_downloadState = state;
    emit downloadStateChanged(state);
}

void CompanionModelManager::setIdleUnloadMsForTesting(int ms)
{
    m_idleTimer.setInterval(ms);
}

quint64 CompanionModelManager::submit(Lane lane, const QString& prompt,
                                      const GenerationParams& params)
{
    const quint64 jobId = m_nextJobId++;
    if (!isModelInstalled()) {
        QMetaObject::invokeMethod(
            this,
            [this, jobId] {
                emit failed(jobId,
                            tr("Local AI model is not enabled or not downloaded yet."));
            },
            Qt::QueuedConnection);
        return jobId;
    }
    ensureBackend();
    m_idleTimer.stop();

    Job job;
    job.id = jobId;
    job.lane = lane;
    job.prompt = prompt;
    job.params = params;

    if (!m_running.has_value()) {
        startJob(std::move(job));
        return jobId;
    }
    if (lane == Lane::Chat) {
        m_waitingChat.push_back(std::move(job));
        if (m_running->lane == Lane::Helper && !m_running->cancelRequested) {
            // Interrupt the helper at the next token; finishRunning parks
            // and re-runs it after the chat (unless superseded/cancelled).
            m_running->preempted = true;
            m_activeRequestId.store(0);
        }
        return jobId;
    }
    // Helper: single waiting slot, latest wins.
    dropWaitingHelper();
    m_waitingHelper = std::move(job);
    return jobId;
}

void CompanionModelManager::dropWaitingHelper()
{
    if (m_waitingHelper.has_value()) {
        const quint64 droppedId = m_waitingHelper->id;
        m_waitingHelper.reset();
        QMetaObject::invokeMethod(
            this, [this, droppedId] { emit completed(droppedId, QString(), true); },
            Qt::QueuedConnection);
    }
}

void CompanionModelManager::cancel(quint64 jobId)
{
    if (jobId == 0) {
        return;
    }
    if (m_running.has_value() && m_running->id == jobId) {
        m_running->cancelRequested = true;
        m_running->preempted = false;
        m_activeRequestId.store(0);
        return;
    }
    for (auto it = m_waitingChat.begin(); it != m_waitingChat.end(); ++it) {
        if (it->id == jobId) {
            m_waitingChat.erase(it);
            QMetaObject::invokeMethod(
                this, [this, jobId] { emit completed(jobId, QString(), true); },
                Qt::QueuedConnection);
            return;
        }
    }
    if (m_waitingHelper.has_value() && m_waitingHelper->id == jobId) {
        dropWaitingHelper();
    }
}

void CompanionModelManager::unload()
{
    m_idleTimer.stop();
    if (m_running.has_value()) {
        m_running->cancelRequested = true;
        m_running->preempted = false;
        m_activeRequestId.store(0);
    }
    while (!m_waitingChat.empty()) {
        const quint64 droppedId = m_waitingChat.front().id;
        m_waitingChat.pop_front();
        QMetaObject::invokeMethod(
            this, [this, droppedId] { emit completed(droppedId, QString(), true); },
            Qt::QueuedConnection);
    }
    dropWaitingHelper();
    m_lastLane.reset();
    if (m_backend != nullptr && m_workerThread.isRunning()) {
        // Queued behind any in-flight generation; cancellation stops that
        // at the next token, then the unload runs on the worker thread.
        QMetaObject::invokeMethod(m_backend, &CompanionBackend::unloadModel,
                                  Qt::QueuedConnection);
    }
}

void CompanionModelManager::unloadBlocking()
{
    unload();
    if (m_backend != nullptr && m_workerThread.isRunning()
        && QThread::currentThread() != &m_workerThread) {
        QMetaObject::invokeMethod(m_backend, &CompanionBackend::unloadModel,
                                  Qt::BlockingQueuedConnection);
    }
}

void CompanionModelManager::startJob(Job job)
{
    if (m_backend == nullptr) {
        // Backend torn down by a reconfigure while this job was queued.
        emit completed(job.id, QString(), true);
        restartIdleTimerIfIdle();
        return;
    }
    const bool laneSwitch = m_lastLane.has_value() && *m_lastLane != job.lane;
    m_lastLane = job.lane;
    m_running = job;
    m_activeRequestId.store(job.id);
    CompanionBackend* backend = m_backend;
    if (laneSwitch) {
        // Feature switch: clear engine active state (KV/history) before the
        // next feature's prompt runs. Queued on the worker thread ahead of
        // generate(), so ordering is guaranteed. Same-lane back-to-back
        // jobs skip this and reuse the warm model as-is.
        QMetaObject::invokeMethod(backend, &CompanionBackend::resetState,
                                  Qt::QueuedConnection);
    }
    QMetaObject::invokeMethod(
        backend,
        [backend, job] { backend->generate(job.id, job.prompt, job.params); },
        Qt::QueuedConnection);
}

void CompanionModelManager::startNextIfIdle()
{
    if (m_running.has_value()) {
        return;
    }
    if (!m_waitingChat.empty()) {
        Job next = std::move(m_waitingChat.front());
        m_waitingChat.pop_front();
        startJob(std::move(next));
        return;
    }
    if (m_waitingHelper.has_value()) {
        Job next = std::move(*m_waitingHelper);
        m_waitingHelper.reset();
        startJob(std::move(next));
        return;
    }
    restartIdleTimerIfIdle();
}

void CompanionModelManager::restartIdleTimerIfIdle()
{
    if (!m_running.has_value() && !hasWaitingWork()) {
        m_idleTimer.start();
    }
}

void CompanionModelManager::finishRunning(const QString& text, bool cancelled,
                                          bool failed, const QString& errorMessage)
{
    Job finished = std::move(*m_running);
    m_running.reset();
    m_activeRequestId.store(0);

    const bool parkForRerun = finished.preempted && !finished.cancelRequested
        && finished.lane == Lane::Helper && finished.reruns < kMaxHelperReruns
        && isModelInstalled() && m_backend != nullptr;
    if (parkForRerun) {
        // Interrupted by chat: no completion is emitted yet. The helper
        // re-runs after the chat unless a newer helper supersedes it in
        // the waiting slot, its owner cancels it, or the model unloads.
        finished.preempted = false;
        ++finished.reruns;
        if (!m_waitingHelper.has_value()) {
            m_waitingHelper = std::move(finished);
        } else {
            // A newer helper already claimed the slot while this one was
            // being interrupted: latest wins, this one is dropped.
            emit completed(finished.id, QString(), true);
        }
        startNextIfIdle();
        return;
    }

    if (failed) {
        emit this->failed(finished.id, errorMessage);
    } else {
        emit completed(finished.id, text, cancelled || finished.cancelRequested);
    }
    startNextIfIdle();
}

} // namespace moodboost::companion

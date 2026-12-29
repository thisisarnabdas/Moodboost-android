// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "CompanionTypes.h"

#include <QObject>
#include <QTimer>
#include <QVariantList>

namespace moodboost::companion {
class CompanionDownloader;
class CompanionModelManager;
} // namespace moodboost::companion

// On-device LLM companion for Android: desktop Moodboost companion port.
//
//  - Single model profile ("standard"): the official taobao-mnn
//    MNN-Pocket-0.3B-MNN INT4 multi-file manifest (data/ai_models.json,
//    pinned revision, per-file size + SHA-256), downloaded with the
//    desktop CompanionDownloader (resume/.part+sidecar per file,
//    Range/If-Range, strict Content-Range, retry/backoff, SHA gate,
//    staging folder + installed.json marker + atomic rename publish).
//  - Inference: MNN 3.6.2 via the shared CompanionModelManager (one
//    engine/model/worker thread process-wide). generateChat() submits
//    to the manager's high-priority Chat lane, which interrupts helper
//    jobs (AIService affirmation/reflection/suggestions, low lane,
//    latest-wins waiting slot, parked helpers re-run after chat).
//    One sampler for every feature: temperature 0.8, topK 20 (pinned
//    in CompanionEngine); only the token budget varies per request.
//    Android context 2048, 2-4 threads, lazy load on first generation,
//    idle unload after 3 minutes, unload on app suspend.
//  - English-only gate: the 3-layer desktop EnglishGate
//    (src/ai_helpers/ai/EnglishGate.*) runs inside generateChat() on
//    the last user turn extracted from the ChatML prompt (reflection
//    frame prefix stripped). Crisis handling is the caller's job and
//    must run first, in every language (AppController does); a gate
//    rejection completes with EnglishGate::englishOnlyNotice() via
//    generationFinished() and the model never runs. Callers with raw
//    user text should prefer gating it directly via isEnglish() /
//    englishOnlyNotice() below before building a prompt.
//  - Prompt handling: AppController passes a fully rendered ChatML
//    prompt (system + trimmed history + user + assistant header);
//    it is forwarded verbatim (any legacy "/no_think" prefix is
//    stripped; activeUseNoThink() is always false now). A raw
//    non-ChatML string is treated as a single user message and
//    wrapped in ChatML with a minimal system prompt.
//
// QML API: every pre-existing property/invokable is preserved exactly
// (profiles/activeProfileId/activeDownloaded/loaded/busy/partialText/
// statusText/downloading/downloadProgress/downloadReceived/
// downloadTotal/paused/waitingForNetwork, selectProfile/
// downloadProfile/cancelDownload/pauseDownload/resumeDownload/
// unloadModel). The single Pocket profile is presented through the
// profiles list with the same map keys (id/name/description/filename/
// sizeMB/ramMB/minRamMB/downloaded/active/legacy); "filename" is the
// installed model folder name ("model"). selectProfile() only accepts
// the single profile id. When the model is not downloaded or the
// device is below the minimum RAM, isReady() is false and
// AppController falls back to its built-in replies.
class AiCompanion : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY changed)
    Q_PROPERTY(QString activeProfileId READ activeProfileId NOTIFY changed)
    Q_PROPERTY(bool activeDownloaded READ activeDownloaded NOTIFY changed)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString partialText READ partialText NOTIFY changed)
    Q_PROPERTY(QString statusText READ statusText NOTIFY changed)
    Q_PROPERTY(bool downloading READ downloading NOTIFY changed)
    Q_PROPERTY(double downloadProgress READ downloadProgress NOTIFY changed)
    Q_PROPERTY(qint64 downloadReceived READ downloadReceived NOTIFY changed)
    Q_PROPERTY(qint64 downloadTotal READ downloadTotal NOTIFY changed)
    Q_PROPERTY(bool paused READ paused NOTIFY changed)
    Q_PROPERTY(bool waitingForNetwork READ waitingForNetwork NOTIFY changed)

public:
    explicit AiCompanion(QObject *parent = nullptr);
    ~AiCompanion() override;

    QVariantList profiles() const { return m_profiles; }
    QString activeProfileId() const { return m_activeProfileId; }
    bool activeDownloaded() const;
    bool loaded() const { return m_loaded; }
    bool busy() const { return m_busy; }
    QString partialText() const { return m_partialText; }
    QString statusText() const { return m_statusText; }
    bool downloading() const { return m_downloading; }
    double downloadProgress() const { return m_downloadProgress; }
    qint64 downloadReceived() const { return m_downloadReceived; }
    qint64 downloadTotal() const { return m_downloadTotal; }
    bool paused() const { return m_paused; }
    bool waitingForNetwork() const { return m_waitingForNetwork; }

    // C++ helpers for AppController (signatures preserved).
    bool isProfileDownloaded(const QString &id) const;
    // Installed model folder (multi-file manifest), not a single file.
    QString activeModelPath() const;
    bool activeUseNoThink() const { return false; }
    QString activePromptStyle() const { return QStringLiteral("chatml"); }
    bool isReady() const; // downloaded + RAM gate passed (loads lazily)

    // English gate API for callers holding raw user text. Crisis
    // detection must run before this, in every language.
    Q_INVOKABLE bool isEnglish(const QString &text) const;
    Q_INVOKABLE QString englishOnlyNotice() const;

    Q_INVOKABLE void selectProfile(const QString &id);
    Q_INVOKABLE void downloadProfile(const QString &id);
    Q_INVOKABLE void cancelDownload();
    Q_INVOKABLE void pauseDownload();
    Q_INVOKABLE void resumeDownload();
    Q_INVOKABLE void unloadModel();
    Q_INVOKABLE bool generateChat(const QString &chatmlPrompt, int maxTokens);
    Q_INVOKABLE void cancelGeneration();

signals:
    void changed();
    void generationFinished(const QString &text);
    void generationFailed(const QString &error);

private:
    struct Profile {
        QString id;
        QString name;
        QString description;
        qint64 sizeBytes = 0;
        int ramMb = 0;
        qint64 minRamMb = 0;
    };

    void loadProfile();
    void refreshProfiles();
    void setStatus(const QString &text);
    bool ramInsufficient() const;
    static qint64 detectTotalRamMb();

    // Download wiring (desktop CompanionDownloader core).
    void ensureDownloader();
    qint64 stagedBytes() const;
    QString pausedMarkerPath() const;
    void setPausedMarker(bool paused);
    void onDownloadProgress(qint64 received, qint64 total);
    void onDownloadSucceeded();
    void onDownloadFailed(int error);
    void resetDownloadState(bool keepProgress);
    void syncManagerDownloadState();

    // Generation wiring (shared CompanionModelManager, Chat lane).
    void onManagerPartial(quint64 jobId, const QString &text);
    void onManagerCompleted(quint64 jobId, const QString &text, bool cancelled);
    void onManagerFailed(quint64 jobId, const QString &error);
    void onGenerationTimeout();
    void finishBusy();
    static QString lastUserTurn(const QString &chatmlPrompt);
    static QString gateTextForPrompt(const QString &chatmlPrompt);

    Profile m_profile;
    QVariantList m_profiles;
    QString m_activeProfileId = QStringLiteral("standard");
    moodboost::companion::CompanionRuntimeOptions m_options;

    bool m_loaded = false;
    bool m_busy = false;
    QString m_partialText;
    QString m_statusText = QStringLiteral(
        "No AI model downloaded yet. You can still chat, and the safety replies will work. "
        "Download the model whenever you are ready for full AI replies.");
    bool m_downloading = false;
    bool m_paused = false;
    bool m_waitingForNetwork = false;
    double m_downloadProgress = -1.0;
    qint64 m_downloadReceived = 0;
    qint64 m_downloadTotal = 0;

    moodboost::companion::CompanionDownloader *m_downloader = nullptr;
    moodboost::companion::CompanionModelManager *m_manager = nullptr;
    quint64 m_activeJobId = 0;

    QTimer m_generationTimer; // 180s fail-closed timeout (like desktop)
};

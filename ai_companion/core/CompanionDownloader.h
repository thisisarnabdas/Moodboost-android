// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "CompanionTypes.h"

#include <QElapsedTimer>
#include <QFile>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QTimer>

#include <atomic>
#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

class QNetworkReply;

namespace moodboost::companion {

/// Reliable resumable downloader for the multi-file companion model.
///
/// Files are fetched sequentially, smallest first, into the staging
/// folder (storageDir/model.part). Each file reuses the same machinery:
///  * Bytes are only trusted up to the last fsync'ed offset recorded in
///    the per-file sidecar metadata (<name>.part.meta); any tail beyond
///    it is truncated before resume, so a crash/power loss can never
///    splice in a sparse/zero tail.
///  * Resume sends Range + If-Range (ETag/Last-Modified from the
///    sidecar). A 206 is accepted only with a strictly validated
///    Content-Range; a 200 (range ignored or artifact changed) restarts
///    that file cleanly from byte 0.
///  * Writes are capped at the expected file size; each completed file
///    must pass its manifest SHA-256 before it is renamed from
///    <name>.part to <name> inside staging. Verified files are kept and
///    skipped on later resumes.
///  * Transient network failures retry automatically with exponential
///    backoff + jitter and resume immediately when connectivity returns.
///  * Pause/cancel keep staging + sidecars; progress is aggregate bytes
///    across the whole manifest.
/// Publishing writes installed.json (manifest hash) last inside staging,
/// fsyncs it, removes any previous final folder, then renames staging
/// to storageDir/model in one same-volume rename. A half-published
/// folder therefore never satisfies the installed predicate.
/// It never exposes URLs or filenames in signals.
class CompanionDownloader : public QObject {
    Q_OBJECT

public:
    struct VerifyOutcome {
        enum class Kind {
            Ok,
            Cancelled,
            OpenFailed,
            SizeMismatch,
            HashMismatch
        };
        Kind kind = Kind::OpenFailed;
    };

    explicit CompanionDownloader(CompanionRuntimeOptions options, QObject* parent = nullptr);
    ~CompanionDownloader() override;

    [[nodiscard]] const CompanionRuntimeOptions& options() const noexcept { return m_options; }
    [[nodiscard]] QString finalModelDir() const { return m_options.finalModelDir(); }
    /// True while downloading, verifying, paused, or waiting to auto-retry.
    [[nodiscard]] bool isActive() const noexcept
    {
        return m_reply != nullptr || m_verifying || m_paused || m_waiting;
    }
    [[nodiscard]] bool isPaused() const noexcept { return m_paused; }
    [[nodiscard]] bool isWaitingForNetwork() const noexcept { return m_waiting; }
    /// Aggregate bytes known durable on disk (verified staging files plus
    /// the current file's fsync'ed offset; safe resume point).
    [[nodiscard]] qint64 durableBytes() const noexcept
    {
        return m_completedBytes + m_durableBytes;
    }

    void start();
    void pause();
    void resume();
    void cancel();

signals:
    void progressChanged(qint64 received, qint64 total);
    void verifying();
    void succeeded(const QString& finalModelDir);
    void failed(moodboost::companion::CompanionError error);
    void cancelled();
    void paused();
    void resumed();
    void waitingForNetwork();
    void retryScheduled(int attempt, int delayMs);

private:
    struct PartMeta {
        qint64 assetSizeBytes = 0;
        QString assetSha256Hex;
        QString etag;
        QString lastModified;
        qint64 durableBytes = 0;
        bool valid = false;
    };

    [[nodiscard]] const CompanionManifestFile& currentFile() const
    {
        return m_options.manifest.at(m_currentIndex);
    }
    [[nodiscard]] qint64 aggregateProgress(qint64 currentFileBytes) const noexcept
    {
        return m_completedBytes + currentFileBytes;
    }
    void emitProgress(qint64 currentFileBytes)
    {
        emit progressChanged(aggregateProgress(currentFileBytes),
                             m_options.totalSizeBytes());
    }
    /// Scan staging, refresh m_completedBytes, and select the smallest
    /// incomplete file as current. Returns false when every file is
    /// already verified in staging (caller publishes).
    bool selectNextFile();
    void startAttempt();
    void handleMetaData();
    void handleReadyRead();
    void handleFinished();
    void validateResponseHeaders();
    void beginVerify(quint64 generation);
    void handleVerifyOutcome(const VerifyOutcome& outcome, quint64 generation);
    /// Write the marker inside staging and rename staging -> final.
    void publish();
    void scheduleRetry();
    void retryNow();
    void abortReply();
    void syncPartFile(bool forceMetaWrite);
    void closePartFile();
    void discardPart();
    [[nodiscard]] PartMeta loadMeta() const;
    void saveMeta() const;
    [[nodiscard]] qint64 prepareResumeOffset();
    void onReachabilityChanged();

    CompanionRuntimeOptions m_options;
    QNetworkAccessManager m_nam;
    QNetworkReply* m_reply = nullptr;
    QFile m_partFile;
    QTimer m_retryTimer;
    QElapsedTimer m_sinceSync;

    std::vector<std::size_t> m_order;  ///< Manifest indices, smallest first.
    std::size_t m_currentIndex = 0;    ///< Manifest index being fetched.
    bool m_hasCurrentFile = false;
    qint64 m_completedBytes = 0;  ///< Verified files already in staging.
    qint64 m_offset = 0;          ///< Resume offset of the current attempt.
    qint64 m_written = 0;         ///< Bytes written in the current attempt.
    qint64 m_durableBytes = 0;    ///< Current file's last fsync'ed offset.
    qint64 m_bytesSinceSync = 0;
    int m_serverStatus = 0;
    int m_retryAttempt = 0;
    bool m_rangeRequested = false;
    bool m_headersValidated = false;
    bool m_restartFromScratch = false;  ///< Abort current reply, retry file at 0.
    // One clean restart per file per start(), for each failure class.
    std::vector<bool> m_scratchRestartUsed;
    std::vector<bool> m_integrityRestartUsed;
    bool m_resumedFromPart = false;
    bool m_capReached = false;
    bool m_paused = false;
    bool m_waiting = false;
    bool m_verifying = false;
    bool m_destroying = false;
    quint64 m_generation = 0;
    QString m_etag;
    QString m_lastModified;
    std::optional<CompanionError> m_pendingError;
    std::shared_ptr<std::atomic_bool> m_cancelFlag;
};

} // namespace moodboost::companion

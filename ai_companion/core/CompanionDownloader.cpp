// SPDX-License-Identifier: GPL-3.0-or-later
#include "CompanionDownloader.h"
#include <QMetaObject>
#include <QNetworkReply>

#include "CompanionConfig.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInformation>
#include <QNetworkRequest>
#include <QPointer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStorageInfo>

#include <algorithm>
#include <array>
#include <cstdio>
#include <limits>
#include <thread>

#if defined(Q_OS_UNIX)
#include <unistd.h>
#elif defined(Q_OS_WIN)
#include <io.h>
#endif

namespace moodboost::companion {

namespace {

CompanionDownloader::VerifyOutcome verifyFile(const QString& partPath,
                                              const QString& expectedSha256,
                                              qint64 expectedSize,
                                              std::shared_ptr<std::atomic_bool> cancelFlag)
{
    QFile file(partPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return {CompanionDownloader::VerifyOutcome::Kind::OpenFailed};
    }
    if (file.size() != expectedSize) {
        return {CompanionDownloader::VerifyOutcome::Kind::SizeMismatch};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    std::array<char, 64 * 1024> buffer{};
    while (true) {
        if (cancelFlag && cancelFlag->load()) {
            return {CompanionDownloader::VerifyOutcome::Kind::Cancelled};
        }
        const qint64 read = file.read(buffer.data(), static_cast<qint64>(buffer.size()));
        if (read < 0) {
            return {CompanionDownloader::VerifyOutcome::Kind::OpenFailed};
        }
        if (read == 0) {
            break;
        }
        hash.addData(QByteArrayView(buffer.data(), static_cast<qsizetype>(read)));
    }
    const QByteArray digest = hash.result().toHex().toLower();
    if (digest != expectedSha256.toLatin1().toLower()) {
        return {CompanionDownloader::VerifyOutcome::Kind::HashMismatch};
    }
    return {CompanionDownloader::VerifyOutcome::Kind::Ok};
}

/// Flush Qt buffers and ask the OS to commit bytes to stable storage.
/// Returns false only on a hard error; unsupported platforms degrade to
/// flush-only (the SHA-256 gate still protects integrity).
bool syncFileToDisk(QFile& file)
{
    if (!file.isOpen() || !file.flush() || file.handle() < 0) {
        return false;
    }
#if defined(Q_OS_UNIX)
    return ::fdatasync(file.handle()) == 0;
#elif defined(Q_OS_WIN)
    return ::_commit(file.handle()) == 0;
#else
    return true;
#endif
}

/// Parse "bytes <start>-<end>/<total>" strictly. Returns false on any
/// deviation (including "*" totals, which we refuse to resume against).
bool parseContentRange(const QByteArray& value, qint64& start, qint64& end, qint64& total)
{
    static const QRegularExpression re(
        QStringLiteral(R"(^\s*bytes\s+(\d+)-(\d+)/(\d+)\s*$)"),
        QRegularExpression::CaseInsensitiveOption);
    const auto match = re.match(QString::fromLatin1(value));
    if (!match.hasMatch()) {
        return false;
    }
    bool okStart = false;
    bool okEnd = false;
    bool okTotal = false;
    start = match.captured(1).toLongLong(&okStart);
    end = match.captured(2).toLongLong(&okEnd);
    total = match.captured(3).toLongLong(&okTotal);
    return okStart && okEnd && okTotal && start >= 0 && end >= start && total > end;
}

bool isRetryableStatus(int status)
{
    return status == 408 || status == 425 || status == 429 || status >= 500;
}

} // namespace

CompanionDownloader::CompanionDownloader(CompanionRuntimeOptions options, QObject* parent)
    : QObject(parent)
    , m_options(std::move(options))
{
    m_order.reserve(m_options.manifest.size());
    for (std::size_t i = 0; i < m_options.manifest.size(); ++i) {
        m_order.push_back(i);
    }
    std::stable_sort(m_order.begin(), m_order.end(), [this](std::size_t a, std::size_t b) {
        return m_options.manifest.at(a).sizeBytes < m_options.manifest.at(b).sizeBytes;
    });
    m_scratchRestartUsed.assign(m_options.manifest.size(), false);
    m_integrityRestartUsed.assign(m_options.manifest.size(), false);
    m_nam.setCache(nullptr);
    m_cancelFlag = std::make_shared<std::atomic_bool>(false);
    m_retryTimer.setSingleShot(true);
    connect(&m_retryTimer, &QTimer::timeout, this, &CompanionDownloader::retryNow);

    // Auto-resume the moment connectivity returns. The backoff timer is the
    // fallback when no reachability backend exists on this platform.
    if (QNetworkInformation::loadDefaultBackend()) {
        if (auto* info = QNetworkInformation::instance()) {
            connect(info, &QNetworkInformation::reachabilityChanged, this,
                    [this](QNetworkInformation::Reachability) { onReachabilityChanged(); });
        }
    }
}

CompanionDownloader::~CompanionDownloader()
{
    m_destroying = true;
    ++m_generation;
    m_retryTimer.stop();
    if (m_cancelFlag) {
        m_cancelFlag->store(true);
    }
    abortReply();
    syncPartFile(true);
    closePartFile();
}

void CompanionDownloader::abortReply()
{
    if (m_reply != nullptr) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
}

void CompanionDownloader::closePartFile()
{
    if (m_partFile.isOpen()) {
        m_partFile.flush();
        m_partFile.close();
    }
}

// ---------------------------------------------------------------------------
// Sidecar metadata: which artifact the .part belongs to, the server
// validators to resume against, and how many bytes are durable on disk.
// ---------------------------------------------------------------------------

CompanionDownloader::PartMeta CompanionDownloader::loadMeta() const
{
    PartMeta meta;
    QFile file(m_options.partMetaFilePath(currentFile().name));
    if (!file.open(QIODevice::ReadOnly)) {
        return meta;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) {
        return meta;
    }
    const QJsonObject obj = doc.object();
    meta.assetSizeBytes = obj.value(QStringLiteral("assetSizeBytes")).toInteger(-1);
    meta.assetSha256Hex = obj.value(QStringLiteral("assetSha256Hex")).toString();
    meta.etag = obj.value(QStringLiteral("etag")).toString();
    meta.lastModified = obj.value(QStringLiteral("lastModified")).toString();
    meta.durableBytes = obj.value(QStringLiteral("durableBytes")).toInteger(0);
    const CompanionManifestFile& fileSpec = currentFile();
    meta.valid = meta.assetSizeBytes == fileSpec.sizeBytes
                 && meta.assetSha256Hex.compare(fileSpec.sha256Hex, Qt::CaseInsensitive) == 0
                 && meta.durableBytes >= 0 && meta.durableBytes <= fileSpec.sizeBytes;
    return meta;
}

void CompanionDownloader::saveMeta() const
{
    QJsonObject obj;
    obj.insert(QStringLiteral("name"), currentFile().name);
    obj.insert(QStringLiteral("assetSizeBytes"), currentFile().sizeBytes);
    obj.insert(QStringLiteral("assetSha256Hex"), currentFile().sha256Hex);
    obj.insert(QStringLiteral("etag"), m_etag);
    obj.insert(QStringLiteral("lastModified"), m_lastModified);
    obj.insert(QStringLiteral("durableBytes"), m_durableBytes);
    QSaveFile file(m_options.partMetaFilePath(currentFile().name));
    if (!file.open(QIODevice::WriteOnly)) {
        return; // Best effort: without a sidecar the .part is discarded.
    }
    file.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    file.commit(); // Atomic replace; a crash never leaves a torn meta.
}

void CompanionDownloader::discardPart()
{
    closePartFile();
    QFile::remove(m_options.partFilePath(currentFile().name));
    QFile::remove(m_options.partMetaFilePath(currentFile().name));
    m_durableBytes = 0;
    m_etag.clear();
    m_lastModified.clear();
}

/// Decide the safe resume offset. Only fsync'ed bytes recorded in a valid
/// sidecar are trusted; anything beyond is truncated away. A .part without
/// a valid sidecar is discarded, never adopted.
qint64 CompanionDownloader::prepareResumeOffset()
{
    const QString partPath = m_options.partFilePath(currentFile().name);
    const QFileInfo partInfo(partPath);
    const qint64 expectedSize = currentFile().sizeBytes;
    if (!partInfo.exists() || !partInfo.isFile()) {
        QFile::remove(m_options.partMetaFilePath(currentFile().name));
        m_durableBytes = 0;
        m_etag.clear();
        m_lastModified.clear();
        return 0;
    }

    const PartMeta meta = loadMeta();
    qint64 offset = 0;
    if (meta.valid) {
        m_etag = meta.etag;
        m_lastModified = meta.lastModified;
        offset = std::min({partInfo.size(), meta.durableBytes, expectedSize});
    } else {
        // No valid sidecar: never splice untrusted bytes.
        discardPart();
        return 0;
    }

    if (partInfo.size() != offset) {
        QFile part(partPath);
        if (part.open(QIODevice::ReadWrite)) {
            part.resize(offset); // Drop the non-durable tail.
            syncFileToDisk(part);
            part.close();
        } else {
            discardPart();
            return 0;
        }
    }
    m_durableBytes = offset;
    saveMeta();
    return offset;
}

void CompanionDownloader::syncPartFile(bool forceMetaWrite)
{
    if (!m_partFile.isOpen()) {
        return;
    }
    if (syncFileToDisk(m_partFile)) {
        m_durableBytes = m_offset + m_written;
    }
    m_bytesSinceSync = 0;
    m_sinceSync.restart();
    if (forceMetaWrite) {
        saveMeta();
    }
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

void CompanionDownloader::start()
{
    if (m_destroying || m_reply != nullptr || m_verifying) {
        return;
    }
    if (m_paused || m_waiting) {
        resume();
        return;
    }
    ++m_generation;
    m_cancelFlag = std::make_shared<std::atomic_bool>(false);
    m_retryAttempt = 0;
    std::fill(m_scratchRestartUsed.begin(), m_scratchRestartUsed.end(), false);
    std::fill(m_integrityRestartUsed.begin(), m_integrityRestartUsed.end(), false);
    startAttempt();
}

void CompanionDownloader::pause()
{
    if (m_destroying || m_paused || m_verifying) {
        return;
    }
    if (m_reply == nullptr && !m_waiting) {
        return;
    }
    ++m_generation;
    m_retryTimer.stop();
    abortReply();
    syncPartFile(true);
    closePartFile();
    m_waiting = false;
    m_paused = true;
    m_pendingError.reset();
    emitProgress(m_durableBytes);
    emit paused();
}

void CompanionDownloader::resume()
{
    if (m_destroying || (!m_paused && !m_waiting) || m_reply != nullptr || m_verifying) {
        return;
    }
    m_paused = false;
    m_waiting = false;
    m_retryTimer.stop();
    m_retryAttempt = 0;
    emit resumed();
    startAttempt();
}

void CompanionDownloader::cancel()
{
    if (!isActive()) {
        return;
    }
    ++m_generation;
    m_retryTimer.stop();
    if (m_cancelFlag) {
        m_cancelFlag->store(true);
    }
    abortReply();
    syncPartFile(true); // Keep .part + meta: cancel is resumable later.
    closePartFile();
    m_verifying = false;
    m_paused = false;
    m_waiting = false;
    m_pendingError.reset();
    emitProgress(m_durableBytes);
    emit cancelled();
}

void CompanionDownloader::onReachabilityChanged()
{
    auto* info = QNetworkInformation::instance();
    if (info != nullptr && m_waiting && !m_paused
        && info->reachability() == QNetworkInformation::Reachability::Online) {
        retryNow();
    }
}

void CompanionDownloader::scheduleRetry()
{
    ++m_retryAttempt;
    if (m_retryAttempt > m_options.maxRetryAttempts) {
        m_waiting = false;
        emit failed(CompanionError::Network);
        return;
    }
    const int shift = std::min(m_retryAttempt - 1, 10);
    qint64 delay = static_cast<qint64>(m_options.retryBaseDelayMs) << shift;
    delay = std::min<qint64>(delay, m_options.retryMaxDelayMs);
    const qint64 jitter = delay > 0
                              ? QRandomGenerator::global()->bounded(
                                    static_cast<quint32>(std::min<qint64>(delay / 4 + 1,
                                                                          std::numeric_limits<quint32>::max())))
                              : 0;
    delay += jitter;
    m_waiting = true;
    emitProgress(m_durableBytes);
    emit waitingForNetwork();
    emit retryScheduled(m_retryAttempt, static_cast<int>(delay));
    m_retryTimer.start(static_cast<int>(delay));
}

void CompanionDownloader::retryNow()
{
    if (m_destroying || !m_waiting || m_paused || m_reply != nullptr || m_verifying) {
        return;
    }
    m_retryTimer.stop();
    m_waiting = false;
    emit resumed();
    startAttempt();
}

// ---------------------------------------------------------------------------
// One network attempt
// ---------------------------------------------------------------------------

bool CompanionDownloader::selectNextFile()
{
    // Staging is ours alone: drop anything the current manifest does not
    // name (e.g. files from a superseded manifest) so publish can never
    // carry foreign files into the model folder.
    QStringList keep{QStringLiteral("installed.json")};
    for (const CompanionManifestFile& file : m_options.manifest) {
        keep.push_back(file.name);
        keep.push_back(file.name + QStringLiteral(".part"));
        keep.push_back(file.name + QStringLiteral(".part.meta"));
    }
    const QDir staging(m_options.stagingModelDir());
    const QFileInfoList entries =
        staging.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot);
    for (const QFileInfo& entry : entries) {
        if (keep.contains(entry.fileName())) {
            continue;
        }
        if (entry.isDir()) {
            QDir(entry.absoluteFilePath()).removeRecursively();
        } else {
            QFile::remove(entry.absoluteFilePath());
        }
    }

    m_completedBytes = 0;
    m_hasCurrentFile = false;
    for (const std::size_t index : m_order) {
        const CompanionManifestFile& file = m_options.manifest.at(index);
        const QFileInfo staged(m_options.stagingFilePath(file.name));
        if (staged.exists() && staged.isFile() && staged.size() == file.sizeBytes) {
            // Renamed into place only after its SHA-256 passed, so an
            // exact-size staged file is a verified file: keep and skip.
            m_completedBytes += file.sizeBytes;
            continue;
        }
        if (staged.exists()) {
            QFile::remove(staged.absoluteFilePath()); // Wrong size: never trusted.
        }
        if (!m_hasCurrentFile) {
            m_currentIndex = index;
            m_hasCurrentFile = true;
        }
    }
    return m_hasCurrentFile;
}

void CompanionDownloader::startAttempt()
{
    m_pendingError.reset();
    m_serverStatus = 0;
    m_rangeRequested = false;
    m_headersValidated = false;
    m_restartFromScratch = false;
    m_capReached = false;
    m_written = 0;
    m_bytesSinceSync = 0;
    m_offset = 0;

    if (!m_options.isValid()) {
        emit failed(CompanionError::Storage);
        return;
    }
    if (m_options.isInstalled()) {
        m_completedBytes = m_options.totalSizeBytes();
        m_durableBytes = 0;
        emitProgress(0);
        emit succeeded(m_options.finalModelDir());
        return;
    }
    if (!QDir().mkpath(m_options.stagingModelDir())) {
        emit failed(CompanionError::Storage);
        return;
    }
    if (!selectNextFile()) {
        publish(); // Everything verified in staging (e.g. crash pre-rename).
        return;
    }

    const qint64 expectedSize = currentFile().sizeBytes;
    const qint64 offset = prepareResumeOffset();
    m_offset = offset;
    m_resumedFromPart = offset > 0;

    if (offset == expectedSize) {
        beginVerify(m_generation);
        return;
    }

    // Storage precheck over the whole manifest: bytes still to fetch
    // (verified staging files and the durable part of the current file
    // already occupy disk) plus the safety margin.
    const qint64 remaining = m_options.totalSizeBytes() - aggregateProgress(offset);
    const QStorageInfo storage(m_options.storageDir);
    if (storage.isValid() && storage.bytesAvailable() >= 0) {
        const qint64 available = storage.bytesAvailable();
        constexpr qint64 margin = config::kFreeSpaceMarginBytes;
        if (remaining > available || available - remaining < margin) {
            emit failed(CompanionError::DiskSpace);
            return;
        }
    }

    m_partFile.setFileName(m_options.partFilePath(currentFile().name));
    QIODevice::OpenMode mode = QIODevice::WriteOnly;
    mode |= offset > 0 ? QIODevice::Append : QIODevice::Truncate;
    if (!m_partFile.open(mode)) {
        emit failed(CompanionError::Storage);
        return;
    }
    m_sinceSync.start();

    QNetworkRequest request(currentFile().url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Moodboost/2.0"));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(config::kNetworkTimeoutMs);
    if (offset > 0) {
        request.setRawHeader("Range", QByteArray("bytes=") + QByteArray::number(offset) + "-");
        // If the artifact changed server-side, If-Range makes the server
        // send the whole new artifact (200) instead of a spliced tail.
        if (!m_etag.isEmpty()) {
            request.setRawHeader("If-Range", m_etag.toLatin1());
        } else if (!m_lastModified.isEmpty()) {
            request.setRawHeader("If-Range", m_lastModified.toLatin1());
        }
        m_rangeRequested = true;
    }

    m_reply = m_nam.get(request);
    connect(m_reply, &QNetworkReply::metaDataChanged, this, &CompanionDownloader::handleMetaData);
    connect(m_reply, &QNetworkReply::readyRead, this, &CompanionDownloader::handleReadyRead);
    connect(m_reply, &QNetworkReply::finished, this, &CompanionDownloader::handleFinished);
    emitProgress(m_offset);
}

/// Validate status/headers before a single body byte is written.
void CompanionDownloader::validateResponseHeaders()
{
    if (m_headersValidated || m_reply == nullptr || m_serverStatus == 0) {
        return;
    }
    m_headersValidated = true;
    const qint64 expectedSize = currentFile().sizeBytes;

    const QByteArray etag = m_reply->rawHeader("ETag");
    const QByteArray lastModified = m_reply->rawHeader("Last-Modified");
    if (!etag.isEmpty()) {
        m_etag = QString::fromLatin1(etag);
    }
    if (!lastModified.isEmpty()) {
        m_lastModified = QString::fromLatin1(lastModified);
    }

    if (m_serverStatus == 416) {
        // Range not satisfiable: our offset is stale (artifact shrank or
        // part already complete). Restart cleanly once.
        m_restartFromScratch = true;
        m_reply->abort();
        return;
    }
    if (m_serverStatus == 200) {
        // Whole artifact: either a fresh download, the server ignored
        // Range, or If-Range detected a changed artifact. Either way the
        // only safe move is to truncate and write from byte 0.
        if (m_offset > 0 || m_written > 0) {
            closePartFile();
            m_partFile.setFileName(m_options.partFilePath(currentFile().name));
            if (!m_partFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                m_pendingError = CompanionError::Storage;
                m_reply->abort();
                return;
            }
            m_offset = 0;
            m_written = 0;
            m_durableBytes = 0;
            m_resumedFromPart = false;
            saveMeta();
            emitProgress(0);
        }
    } else if (m_serverStatus == 206) {
        qint64 start = -1;
        qint64 end = -1;
        qint64 total = -1;
        const QByteArray contentRange = m_reply->rawHeader("Content-Range");
        if (!m_rangeRequested || !parseContentRange(contentRange, start, end, total)
            || start != m_offset || total != expectedSize || end != expectedSize - 1) {
            // A 206 that does not exactly continue our durable offset
            // would corrupt the file if appended. Discard and restart.
            m_restartFromScratch = true;
            m_reply->abort();
            return;
        }
    } else {
        return; // Error status: handleFinished classifies retry vs fail.
    }

    // Content-Length shorter than expected means a truncated/wrong body:
    // restart. Longer is tolerated: writes are capped at the artifact size
    // in handleReadyRead and the SHA-256 gate has the final say.
    const QVariant lengthVar = m_reply->header(QNetworkRequest::ContentLengthHeader);
    if (lengthVar.isValid()) {
        const qint64 contentLength = lengthVar.toLongLong();
        const qint64 expectedLength = expectedSize - m_offset;
        if (contentLength >= 0 && contentLength < expectedLength) {
            m_restartFromScratch = true;
            m_reply->abort();
            return;
        }
    }
    saveMeta();
}

void CompanionDownloader::handleMetaData()
{
    if (m_reply == nullptr) {
        return;
    }
    m_serverStatus = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    validateResponseHeaders();
}

void CompanionDownloader::handleReadyRead()
{
    if (m_reply == nullptr) {
        return;
    }
    if (m_serverStatus == 0) {
        m_serverStatus = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    }
    validateResponseHeaders();
    if (m_pendingError.has_value() || m_restartFromScratch) {
        m_reply->readAll();
        return;
    }
    if (m_serverStatus != 0 && m_serverStatus != 200 && m_serverStatus != 206) {
        m_reply->readAll();
        return;
    }
    QByteArray chunk = m_reply->readAll();
    if (chunk.isEmpty()) {
        return;
    }
    if (!m_partFile.isOpen()) {
        m_pendingError = CompanionError::Storage;
        m_reply->abort();
        return;
    }
    // Cap writes at the expected artifact size: an overlong body can never
    // grow the .part past the size the SHA-256 gate expects.
    const qint64 remaining = currentFile().sizeBytes - (m_offset + m_written);
    if (remaining <= 0) {
        m_capReached = true;
        m_reply->abort();
        return;
    }
    if (chunk.size() > remaining) {
        chunk.truncate(static_cast<qsizetype>(remaining));
        m_capReached = true;
    }
    const qint64 written = m_partFile.write(chunk);
    if (written != chunk.size()) {
        m_pendingError = CompanionError::Storage;
        m_reply->abort();
        return;
    }
    m_written += written;
    m_bytesSinceSync += written;
    m_retryAttempt = 0; // Progress resets the backoff ladder.
    if (m_bytesSinceSync >= m_options.fsyncIntervalBytes
        || m_sinceSync.elapsed() >= config::kFsyncIntervalMs) {
        syncPartFile(true);
    }
    emitProgress(m_offset + m_written);
    if (m_capReached) {
        m_reply->abort(); // handleFinished routes to verify.
    }
}

void CompanionDownloader::handleFinished()
{
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (reply == nullptr || reply != m_reply) {
        if (reply != nullptr) {
            reply->deleteLater();
        }
        return;
    }
    if (m_destroying) {
        return;
    }

    if (reply->bytesAvailable() > 0 && !m_pendingError.has_value() && !m_restartFromScratch) {
        handleReadyRead();
    }
    const QNetworkReply::NetworkError networkError = reply->error();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status != 0) {
        m_serverStatus = status;
    }
    abortReply();
    syncPartFile(true);
    closePartFile();

    if (m_pendingError.has_value()) {
        const CompanionError error = *m_pendingError;
        m_pendingError.reset();
        emit failed(error);
        return;
    }
    if (m_restartFromScratch) {
        m_restartFromScratch = false;
        if (!m_scratchRestartUsed.at(m_currentIndex)) {
            m_scratchRestartUsed[m_currentIndex] = true;
            discardPart();
            emitProgress(0);
            startAttempt();
        } else {
            emit failed(CompanionError::Network);
        }
        return;
    }

    const bool complete = (m_offset + m_written == currentFile().sizeBytes);
    if (complete && (m_capReached || networkError == QNetworkReply::NoError
                     || networkError == QNetworkReply::OperationCanceledError)) {
        beginVerify(m_generation);
        return;
    }
    // Abrupt disconnect, timeout, incomplete body, or retryable HTTP
    // status: keep every durable byte and auto-resume with backoff.
    if (networkError != QNetworkReply::NoError || !complete
        || isRetryableStatus(m_serverStatus)) {
        if (m_serverStatus >= 400 && m_serverStatus < 500
            && !isRetryableStatus(m_serverStatus)
            && networkError == QNetworkReply::NoError) {
            emit failed(CompanionError::Network); // e.g. 404: retrying won't help.
            return;
        }
        scheduleRetry();
        return;
    }
    beginVerify(m_generation);
}

// ---------------------------------------------------------------------------
// Verification + atomic publish
// ---------------------------------------------------------------------------

void CompanionDownloader::beginVerify(quint64 generation)
{
    m_verifying = true;
    emit verifying();

    m_durableBytes = currentFile().sizeBytes;
    const QString partPath = m_options.partFilePath(currentFile().name);
    const QString expectedSha = currentFile().sha256Hex;
    const qint64 expectedSize = currentFile().sizeBytes;
    const auto cancelFlag = m_cancelFlag;

    // Android deviation from desktop: plain std::thread instead of
    // QtConcurrent, so the APK does not gain the Qt6::Concurrent module
    // for one hash pass. Same generation/destroying guards on return.
    QPointer<CompanionDownloader> self(this);
    std::thread([self, generation, partPath, expectedSha, expectedSize,
                 cancelFlag]() {
        const VerifyOutcome outcome =
            verifyFile(partPath, expectedSha, expectedSize, cancelFlag);
        if (!self) {
            return;
        }
        QMetaObject::invokeMethod(
            self,
            [self, outcome, generation]() {
                if (!self || self->m_destroying) {
                    return;
                }
                self->handleVerifyOutcome(outcome, generation);
            },
            Qt::QueuedConnection);
    }).detach();
}

void CompanionDownloader::handleVerifyOutcome(const VerifyOutcome& outcome, quint64 generation)
{
    if (generation != m_generation || !m_verifying) {
        return;
    }
    m_verifying = false;
    const CompanionManifestFile& file = currentFile();
    const QString partPath = m_options.partFilePath(file.name);
    const QString stagedPath = m_options.stagingFilePath(file.name);

    switch (outcome.kind) {
    case VerifyOutcome::Kind::Cancelled:
        return;
    case VerifyOutcome::Kind::OpenFailed:
        emit failed(CompanionError::Storage);
        return;
    case VerifyOutcome::Kind::SizeMismatch:
    case VerifyOutcome::Kind::HashMismatch: {
        const bool wasResumed = m_resumedFromPart;
        discardPart(); // Corrupt bytes are never kept or resumed against.
        if (wasResumed && !m_integrityRestartUsed.at(m_currentIndex)) {
            // A resumed file failed integrity: one automatic clean
            // restart of just
            // this file; verified staging files are kept.
            m_integrityRestartUsed[m_currentIndex] = true;
            emitProgress(0);
            startAttempt();
        } else {
            emit failed(CompanionError::Integrity);
        }
        return;
    }
    case VerifyOutcome::Kind::Ok:
        break;
    }

    // Verified: promote <name>.part to <name> inside staging. From here
    // the file is skipped on every later resume (see selectNextFile).
    QFile::remove(stagedPath);
    if (!QFile::rename(partPath, stagedPath)) {
        emit failed(CompanionError::Storage);
        return;
    }
    QFile::remove(m_options.partMetaFilePath(file.name));
    m_completedBytes += file.sizeBytes;
    m_durableBytes = 0;
    m_offset = 0;
    m_written = 0;
    m_etag.clear();
    m_lastModified.clear();
    emitProgress(0);

    if (!selectNextFile()) {
        publish();
        return;
    }
    startAttempt();
}

void CompanionDownloader::publish()
{
    // Marker last, inside staging, fsync'ed before the rename: a crash
    // anywhere before the rename leaves either the old final folder or
    // a complete staging folder that the next start() publishes as-is.
    QJsonArray files;
    for (const CompanionManifestFile& file : m_options.manifest) {
        QJsonObject entry;
        entry.insert(QStringLiteral("name"), file.name);
        entry.insert(QStringLiteral("size"), file.sizeBytes);
        entry.insert(QStringLiteral("sha256"), file.sha256Hex.toLower());
        files.push_back(entry);
    }
    QJsonObject marker;
    marker.insert(QStringLiteral("manifest_hash"), m_options.manifestHashHex());
    marker.insert(QStringLiteral("total_size"), m_options.totalSizeBytes());
    marker.insert(QStringLiteral("files"), files);

    {
        QSaveFile markerFile(m_options.stagingMarkerPath());
        if (!markerFile.open(QIODevice::WriteOnly)
            || markerFile.write(QJsonDocument(marker).toJson(QJsonDocument::Compact)) < 0
            || !markerFile.commit()) {
            emit failed(CompanionError::Storage);
            return;
        }
        QFile written(m_options.stagingMarkerPath());
        if (written.open(QIODevice::ReadWrite)) {
            syncFileToDisk(written);
            written.close();
        }
    }

    const QString finalDir = m_options.finalModelDir();
    const QString stagingDir = m_options.stagingModelDir();
    // Any previous final folder here failed the installed predicate
    // (startAttempt short-circuits otherwise), so it is removed only
    // now that staging is complete and verified.
    if (QFileInfo::exists(finalDir) && !QDir(finalDir).removeRecursively()) {
        emit failed(CompanionError::Storage);
        return;
    }
    if (!QDir().rename(stagingDir, finalDir)) {
        emit failed(CompanionError::Storage);
        return;
    }
    m_completedBytes = m_options.totalSizeBytes();
    m_durableBytes = 0;
    m_hasCurrentFile = false;
    emitProgress(0);
    emit succeeded(finalDir);
}

} // namespace moodboost::companion

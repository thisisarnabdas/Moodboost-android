// SPDX-License-Identifier: GPL-3.0-or-later
#include "AiCompanion.h"

#include "CompanionConfig.h"
#include "CompanionDownloader.h"
#include "CompanionEngine.h"
#include "CompanionModelManager.h"
#include "ai/EnglishGate.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QRegularExpression>

using moodboost::companion::CompanionDownloader;
using moodboost::companion::CompanionError;
using moodboost::companion::CompanionModelManager;
using moodboost::companion::GenerationParams;

AiCompanion::AiCompanion(QObject *parent)
    : QObject(parent)
    , m_options(moodboost::companion::CompanionRuntimeOptions::fromDefaults())
    , m_manager(&CompanionModelManager::instance())
{
    loadProfile();

    // Obsolete single-file artifacts and any model folder that does not
    // match the current manifest can never be used again (desktop
    // setup()); the staging folder is kept for download resume.
    for (const QString &obsoletePath : m_options.obsoleteArtifactPaths()) {
        QFile::remove(obsoletePath);
    }
    if (!m_options.isInstalled()) {
        QDir(m_options.finalModelDir()).removeRecursively();
    }

    m_generationTimer.setSingleShot(true);
    m_generationTimer.setInterval(moodboost::companion::config::kGenerationTimeoutMs);
    connect(&m_generationTimer, &QTimer::timeout, this, &AiCompanion::onGenerationTimeout);

    // Shared single engine/model with the helper tasks. This class
    // reports download-state transitions; the manager owns the worker
    // thread, priority lanes and idle unload.
    m_manager->configure(m_options.finalModelDir(), m_options.isInstalled());
    connect(m_manager, &CompanionModelManager::partialText, this,
            &AiCompanion::onManagerPartial);
    connect(m_manager, &CompanionModelManager::completed, this,
            &AiCompanion::onManagerCompleted);
    connect(m_manager, &CompanionModelManager::failed, this,
            &AiCompanion::onManagerFailed);
    connect(m_manager, &CompanionModelManager::modelLoaded, this, [this] {
        m_loaded = true;
        emit changed();
    });
    connect(m_manager, &CompanionModelManager::modelUnloaded, this, [this] {
        m_loaded = false;
        emit changed();
    });

    // Android lifecycle: backgrounding (suspend) cancels chat and
    // unloads the shared model, freeing RAM for other apps; it reloads
    // lazily on the next generation. Inactive/Hidden are transient
    // (dialogs, recents) and deliberately do not unload. Downloads are
    // left alone: the downloader retries/resumes on its own.
    if (auto *guiApp = qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        connect(guiApp, &QGuiApplication::applicationStateChanged, this,
                [this](Qt::ApplicationState state) {
                    if (state == Qt::ApplicationSuspended) {
                        cancelGeneration();
                        m_manager->unload();
                    }
                });
    }

    refreshProfiles();
    if (activeDownloaded() && ramInsufficient()) {
        setStatus(QStringLiteral(
            "This phone does not have enough RAM for the on-device model, so the "
            "companion is using prepared replies only. Safety replies still work."));
    } else if (activeDownloaded()) {
        setStatus(QStringLiteral("AI model downloaded, it loads on first use, fully offline."));
    } else if (stagedBytes() > 0) {
        if (QFileInfo::exists(pausedMarkerPath())) {
            // User paused before the app closed: stay paused.
            m_paused = true;
            m_downloadTotal = m_profile.sizeBytes;
            m_downloadReceived = stagedBytes();
            m_downloadProgress = m_downloadTotal > 0
                ? static_cast<double>(m_downloadReceived) / static_cast<double>(m_downloadTotal)
                : -1.0;
            setStatus(QStringLiteral("Download paused (%1 of %2 MB saved). Tap Resume download to continue.")
                          .arg(QString::number(m_downloadReceived / (1024 * 1024)),
                               QString::number(m_downloadTotal / (1024 * 1024))));
        } else {
            // Resume an interrupted download (app closed/killed mid-download).
            QTimer::singleShot(1500, this, [this] { downloadProfile(m_activeProfileId); });
        }
    }
}

AiCompanion::~AiCompanion()
{
    // Cancel only this chat job; the shared manager/model outlives us
    // and stays available to helper tasks (idle unload handles rest).
    if (m_activeJobId != 0) {
        m_manager->cancel(m_activeJobId);
        m_activeJobId = 0;
    }
    if (m_downloader) {
        m_downloader->cancel(); // keeps staging + sidecars for resume
    }
}

void AiCompanion::loadProfile()
{
    // Defaults first (compile-time manifest), then data/ai_models.json
    // overrides presentation fields and, when its files[] manifest is
    // complete and valid, the runtime manifest itself. The two are
    // pinned to the same revision/size/SHA values; keep them in sync.
    m_profile.id = m_activeProfileId;
    m_profile.name = QStringLiteral("AI companion (English only)");
    m_profile.description = QStringLiteral(
        "Local English-only companion model for everyday chat, affirmations, and reflections.");
    m_profile.sizeBytes = m_options.totalSizeBytes();
    m_profile.ramMb = 512;
    m_profile.minRamMb = 1024;

    QFile f(QStringLiteral(":/data/ai_models.json"));
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    const QJsonArray profiles = root.value(QStringLiteral("profiles")).toArray();
    if (profiles.isEmpty()) {
        return;
    }
    const QJsonObject o = profiles.first().toObject();
    m_profile.id = o.value(QStringLiteral("id")).toString(m_profile.id);
    m_activeProfileId = m_profile.id;
    m_profile.name = o.value(QStringLiteral("name")).toString(m_profile.name);
    m_profile.description = o.value(QStringLiteral("description")).toString(m_profile.description);
    m_profile.sizeBytes = o.value(QStringLiteral("total_size")).toVariant().toLongLong();
    if (m_profile.sizeBytes <= 0) {
        m_profile.sizeBytes = o.value(QStringLiteral("size_bytes")).toVariant().toLongLong();
    }
    m_profile.ramMb = o.value(QStringLiteral("ram_mb_approx")).toInt(m_profile.ramMb);
    m_profile.minRamMb = o.value(QStringLiteral("min_ram_mb")).toVariant().toLongLong();
    if (m_profile.minRamMb <= 0) {
        m_profile.minRamMb = m_profile.ramMb;
    }

    std::vector<moodboost::companion::CompanionManifestFile> manifest;
    for (const QJsonValue &v : o.value(QStringLiteral("files")).toArray()) {
        const QJsonObject file = v.toObject();
        moodboost::companion::CompanionManifestFile entry;
        entry.name = file.value(QStringLiteral("name")).toString();
        entry.url = QUrl(file.value(QStringLiteral("url")).toString());
        entry.sizeBytes = file.value(QStringLiteral("size")).toVariant().toLongLong();
        entry.sha256Hex = file.value(QStringLiteral("sha256")).toString().toLower();
        manifest.push_back(std::move(entry));
    }
    if (!manifest.empty()) {
        moodboost::companion::CompanionRuntimeOptions options = m_options;
        options.manifest = std::move(manifest);
        if (options.isValid()) {
            m_options = std::move(options);
            m_profile.sizeBytes = m_options.totalSizeBytes();
        }
    }
}

bool AiCompanion::isProfileDownloaded(const QString &id) const
{
    return id == m_profile.id && m_options.isInstalled();
}

bool AiCompanion::activeDownloaded() const
{
    return isProfileDownloaded(m_activeProfileId);
}

QString AiCompanion::activeModelPath() const
{
    return m_options.finalModelDir();
}

qint64 AiCompanion::detectTotalRamMb()
{
    QFile file(QStringLiteral("/proc/meminfo"));
    if (file.open(QIODevice::ReadOnly)) {
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (const QString &line : lines) {
            if (line.startsWith(QStringLiteral("MemTotal:"))) {
                const QStringList parts = line.simplified().split(QLatin1Char(' '));
                if (parts.size() >= 2) {
                    bool ok = false;
                    const qint64 kb = parts.at(1).toLongLong(&ok);
                    if (ok) {
                        return kb / 1024;
                    }
                }
            }
        }
    }
    return -1; // unknown: allow rather than block on a missing signal
}

bool AiCompanion::ramInsufficient() const
{
    if (m_profile.minRamMb <= 0) {
        return false;
    }
    const qint64 total = detectTotalRamMb();
    return total >= 0 && total < m_profile.minRamMb;
}

bool AiCompanion::isReady() const
{
    // Weak-device gate: below the minimum RAM the model never starts;
    // templates-only mode (deterministic safety replies unaffected).
    return activeDownloaded() && !ramInsufficient();
}

bool AiCompanion::isEnglish(const QString &text) const
{
    return moodboost::EnglishGate::isEnglish(text);
}

QString AiCompanion::englishOnlyNotice() const
{
    return moodboost::EnglishGate::englishOnlyNotice();
}

void AiCompanion::refreshProfiles()
{
    m_profiles = QVariantList{QVariantMap{
        {QStringLiteral("id"), m_profile.id},
        {QStringLiteral("name"), m_profile.name},
        {QStringLiteral("description"), m_profile.description},
        {QStringLiteral("filename"), QStringLiteral("model")},
        {QStringLiteral("sizeMB"),
         QString::number(m_profile.sizeBytes / (1024 * 1024)) + QStringLiteral(" MB")},
        {QStringLiteral("ramMB"), m_profile.ramMb},
        {QStringLiteral("minRamMB"), m_profile.minRamMb},
        {QStringLiteral("downloaded"), activeDownloaded()},
        {QStringLiteral("active"), true},
        {QStringLiteral("legacy"), false},
    }};
    emit changed();
}

void AiCompanion::setStatus(const QString &text)
{
    m_statusText = text;
    emit changed();
}

void AiCompanion::selectProfile(const QString &id)
{
    if (id != m_profile.id) {
        return; // single profile; unknown ids are ignored
    }
    m_activeProfileId = id;
    if (!m_downloading && !m_paused) {
        if (activeDownloaded() && ramInsufficient()) {
            setStatus(QStringLiteral(
                          "This phone has less than %1 GB RAM, so the companion is using "
                          "prepared replies only. Safety replies still work.")
                          .arg(QString::number(m_profile.minRamMb / 1024.0, 'f', 1)));
        } else {
            setStatus(activeDownloaded()
                          ? QStringLiteral("%1 is ready. It will load the first time you chat, fully offline.")
                                .arg(m_profile.name)
                          : QStringLiteral("%1 not downloaded yet (~%2 MB). Downloads once over Wi-Fi; chat is then offline forever.")
                                .arg(m_profile.name,
                                     QString::number(m_profile.sizeBytes / (1024 * 1024))));
        }
    }
    refreshProfiles();
}

// ---- Download (desktop CompanionDownloader core) ---------------------------

QString AiCompanion::pausedMarkerPath() const
{
    return m_options.stagingModelDir() + QStringLiteral(".paused");
}

void AiCompanion::setPausedMarker(bool paused)
{
    if (paused) {
        QDir().mkpath(m_options.storageDir);
        QFile marker(pausedMarkerPath());
        if (marker.open(QIODevice::WriteOnly)) {
            marker.write("paused\n");
        }
    } else {
        QFile::remove(pausedMarkerPath());
    }
}

qint64 AiCompanion::stagedBytes() const
{
    qint64 total = 0;
    for (const auto &file : m_options.manifest) {
        total += qMin<qint64>(QFileInfo(m_options.stagingFilePath(file.name)).size(),
                              file.sizeBytes);
        total += qMin<qint64>(QFileInfo(m_options.partFilePath(file.name)).size(),
                              file.sizeBytes);
    }
    return qMin<qint64>(total, m_options.totalSizeBytes());
}

void AiCompanion::syncManagerDownloadState()
{
    using State = CompanionModelManager::DownloadState;
    if (activeDownloaded()) {
        m_manager->setDownloadState(State::Installed);
    } else if (m_downloading || m_paused || m_waitingForNetwork) {
        m_manager->setDownloadState(State::Downloading);
    } else {
        m_manager->setDownloadState(State::NotInstalled);
    }
}

void AiCompanion::ensureDownloader()
{
    if (m_downloader) {
        return;
    }
    m_downloader = new CompanionDownloader(m_options, this);
    connect(m_downloader, &CompanionDownloader::progressChanged, this,
            &AiCompanion::onDownloadProgress);
    connect(m_downloader, &CompanionDownloader::verifying, this, [this] {
        m_downloading = true;
        m_waitingForNetwork = false;
        setStatus(QStringLiteral("Verifying the model files…"));
    });
    connect(m_downloader, &CompanionDownloader::succeeded, this,
            [this](const QString &) { onDownloadSucceeded(); });
    connect(m_downloader, &CompanionDownloader::failed, this,
            [this](CompanionError error) { onDownloadFailed(static_cast<int>(error)); });
    connect(m_downloader, &CompanionDownloader::cancelled, this, [this] {
        const qint64 saved = m_downloadReceived;
        resetDownloadState(false);
        setStatus(QStringLiteral("Download cancelled. Tap Resume download to continue where you left off (%1 MB saved).")
                      .arg(QString::number(saved / (1024 * 1024))));
        syncManagerDownloadState();
        emit changed();
    });
    connect(m_downloader, &CompanionDownloader::paused, this, [this] {
        m_downloading = false;
        m_paused = true;
        m_waitingForNetwork = false;
        setPausedMarker(true);
        setStatus(QStringLiteral("Download paused (%1 of %2 MB saved). Tap Resume download to continue.")
                      .arg(QString::number(m_downloadReceived / (1024 * 1024)),
                           QString::number(m_downloadTotal / (1024 * 1024))));
        syncManagerDownloadState();
        emit changed();
    });
    connect(m_downloader, &CompanionDownloader::resumed, this, [this] {
        m_downloading = true;
        m_paused = false;
        m_waitingForNetwork = false;
        setPausedMarker(false);
        setStatus(QStringLiteral("Downloading %1 (%2 MB)… keep the app open.")
                      .arg(m_profile.name,
                           QString::number(m_profile.sizeBytes / (1024 * 1024))));
        syncManagerDownloadState();
        emit changed();
    });
    connect(m_downloader, &CompanionDownloader::waitingForNetwork, this, [this] {
        m_downloading = true; // auto-retry in progress: Cancel stays visible
        m_waitingForNetwork = true;
        setStatus(QStringLiteral("Connection lost. Download will resume automatically (%1 MB saved)…")
                      .arg(QString::number(m_downloadReceived / (1024 * 1024))));
        syncManagerDownloadState();
        emit changed();
    });
}

void AiCompanion::resetDownloadState(bool keepProgress)
{
    m_downloading = false;
    m_paused = false;
    m_waitingForNetwork = false;
    if (!keepProgress) {
        m_downloadProgress = -1.0;
        m_downloadReceived = 0;
        m_downloadTotal = 0;
    }
}

void AiCompanion::onDownloadProgress(qint64 received, qint64 total)
{
    m_downloadReceived = received;
    m_downloadTotal = total;
    m_downloadProgress = total > 0
        ? qMin(1.0, static_cast<double>(received) / static_cast<double>(total))
        : -1.0;
    emit changed();
}

void AiCompanion::downloadProfile(const QString &id)
{
    if (id != m_profile.id) {
        return;
    }
    if (m_downloading) {
        // Download tapped again while paused/waiting is a resume.
        if ((m_paused || m_waitingForNetwork) && m_downloader) {
            m_downloader->resume();
        }
        return;
    }
    if (activeDownloaded()) {
        selectProfile(id);
        setStatus(QStringLiteral("%1 is already downloaded.").arg(m_profile.name));
        return;
    }
    QDir().mkpath(m_options.storageDir);
    ensureDownloader();
    setPausedMarker(false);
    const qint64 existing = stagedBytes();
    m_downloading = true;
    m_paused = false;
    m_waitingForNetwork = false;
    m_downloadReceived = existing;
    m_downloadTotal = m_profile.sizeBytes;
    m_downloadProgress = m_downloadTotal > 0
        ? static_cast<double>(existing) / static_cast<double>(m_downloadTotal)
        : -1.0;
    setStatus(existing > 0
                  ? QStringLiteral("Resuming download of %1 (%2 of %3 MB)… keep the app open.")
                        .arg(m_profile.name, QString::number(existing / (1024 * 1024)),
                             QString::number(m_profile.sizeBytes / (1024 * 1024)))
                  : QStringLiteral("Downloading %1 (%2 MB)… keep the app open.")
                        .arg(m_profile.name,
                             QString::number(m_profile.sizeBytes / (1024 * 1024))));
    syncManagerDownloadState();
    emit changed();
    m_downloader->start(); // resumes from staging/.part+sidecars, or unpauses
}

void AiCompanion::pauseDownload()
{
    if (m_downloader && (m_downloading || m_waitingForNetwork)) {
        m_downloader->pause();
    }
}

void AiCompanion::resumeDownload()
{
    if (m_downloader && (m_paused || m_waitingForNetwork)) {
        m_downloader->resume();
        return;
    }
    if (m_paused) {
        // Paused marker restored after an app restart: no downloader yet.
        downloadProfile(m_activeProfileId);
    }
}

void AiCompanion::cancelDownload()
{
    setPausedMarker(false);
    if (m_downloader && (m_downloading || m_paused || m_waitingForNetwork)) {
        m_downloader->cancel(); // keeps staging: cancel is resumable
        return;
    }
    resetDownloadState(false);
    syncManagerDownloadState();
    emit changed();
}

void AiCompanion::onDownloadSucceeded()
{
    resetDownloadState(false);
    setPausedMarker(false);
    m_manager->configure(m_options.finalModelDir(), true);
    refreshProfiles();
    setStatus(ramInsufficient()
                  ? QStringLiteral("%1 downloaded and verified. This phone has less than %2 GB RAM, so the companion is using prepared replies only. Safety replies still work.")
                        .arg(m_profile.name,
                             QString::number(m_profile.minRamMb / 1024.0, 'f', 1))
                  : QStringLiteral("%1 downloaded and verified. Chat now runs fully on this device.")
                        .arg(m_profile.name));
    syncManagerDownloadState();
    emit changed();
}

void AiCompanion::onDownloadFailed(int error)
{
    const qint64 saved = m_downloadReceived;
    resetDownloadState(false);
    switch (static_cast<CompanionError>(error)) {
    case CompanionError::DiskSpace:
        setStatus(QStringLiteral("Not enough free space on this phone for the model. Free some space, then tap Download to resume (%1 MB saved).")
                      .arg(QString::number(saved / (1024 * 1024))));
        break;
    case CompanionError::Integrity:
        setStatus(QStringLiteral("The downloaded model failed its integrity check and was discarded. Please retry."));
        break;
    case CompanionError::Storage:
        setStatus(QStringLiteral("Could not save the model on this device. Tap Resume download to continue where you left off (%1 MB saved).")
                      .arg(QString::number(saved / (1024 * 1024))));
        break;
    default:
        setStatus(QStringLiteral("Download failed. Please check your connection and try again, it will resume where it left off (%1 MB saved).")
                      .arg(QString::number(saved / (1024 * 1024))));
        break;
    }
    syncManagerDownloadState();
    emit changed();
}

// ---- Generation (shared manager, Chat lane) --------------------------------

QString AiCompanion::lastUserTurn(const QString &chatmlPrompt)
{
    const QString marker = QStringLiteral("<|im_start|>user\n");
    const qsizetype start = chatmlPrompt.lastIndexOf(marker);
    if (start < 0) {
        return {};
    }
    const qsizetype contentStart = start + marker.size();
    const qsizetype end = chatmlPrompt.indexOf(QStringLiteral("<|im_end|>"), contentStart);
    if (end < 0) {
        return {};
    }
    return chatmlPrompt.mid(contentStart, end - contentStart);
}

QString AiCompanion::gateTextForPrompt(const QString &chatmlPrompt)
{
    QString user = lastUserTurn(chatmlPrompt);
    if (user.isEmpty()) {
        return chatmlPrompt; // raw user text
    }
    // Reflection prompts frame the note in English; gate the note only.
    static const QRegularExpression kReflectionFrame(
        QStringLiteral("^Please share a brief, supportive reflection on my [^:\\n]* entry:\\n"));
    user.remove(kReflectionFrame);
    return user;
}

bool AiCompanion::generateChat(const QString &chatmlPrompt, int maxTokens)
{
    if (m_busy || !isReady()) {
        return false;
    }
    // English gate (defence in depth; caller already ran crisis +
    // language handling on the raw text). Rejection completes with
    // the fixed notice and the model never runs.
    if (!moodboost::EnglishGate::isEnglish(gateTextForPrompt(chatmlPrompt))) {
        m_busy = true;
        m_partialText.clear();
        emit changed();
        QMetaObject::invokeMethod(
            this,
            [this] {
                m_busy = false;
                setStatus(QStringLiteral("On-device AI reply ready."));
                emit generationFinished(moodboost::EnglishGate::englishOnlyNotice());
                emit changed();
            },
            Qt::QueuedConnection);
        return true;
    }

    QString prompt = chatmlPrompt;
    prompt.replace(QStringLiteral("<|im_start|>system\n/no_think\n"),
                   QStringLiteral("<|im_start|>system\n"));
    if (!prompt.contains(QStringLiteral("<|im_start|>"))) {
        // Raw user text: wrap in ChatML (Pocket chat template).
        prompt = QStringLiteral(
                     "<|im_start|>system\nYou are Moodboost Companion, an offline, "
                     "privacy-first supportive-listening assistant. Reply in English "
                     "only, warmly and briefly.<|im_end|>\n<|im_start|>user\n%1<|im_end|>\n"
                     "<|im_start|>assistant\n")
                     .arg(chatmlPrompt.trimmed());
    }

    m_busy = true;
    m_partialText.clear();
    m_generationTimer.start();
    setStatus(QStringLiteral("Thinking on-device… (first reply loads the model, ~seconds)"));
    // Chat lane: interrupts any running helper; only the token budget
    // varies (single temperature 0.8 / topK 20 sampler in the engine).
    m_activeJobId = m_manager->submit(CompanionModelManager::Lane::Chat, prompt,
                                      GenerationParams::helper(qBound(32, maxTokens, 512)));
    return true;
}

void AiCompanion::cancelGeneration()
{
    m_generationTimer.stop();
    if (m_activeJobId != 0) {
        // Completion arrives as cancelled; onManagerCompleted clears
        // busy silently (no finished/failed), as before.
        m_manager->cancel(m_activeJobId);
    }
}

void AiCompanion::unloadModel()
{
    cancelGeneration();
    m_manager->unload(); // cancels all lanes + unloads shared model
}

void AiCompanion::finishBusy()
{
    m_generationTimer.stop();
    m_activeJobId = 0;
    m_busy = false;
    m_partialText.clear();
}

void AiCompanion::onGenerationTimeout()
{
    if (!m_busy || m_activeJobId == 0) {
        return;
    }
    const quint64 jobId = m_activeJobId;
    finishBusy();
    m_manager->cancel(jobId);
    setStatus(QStringLiteral("AI model error: Generation timed out after 180 seconds."));
    emit generationFailed(QStringLiteral("Generation timed out after 180 seconds."));
    emit changed();
}

void AiCompanion::onManagerPartial(quint64 jobId, const QString &text)
{
    if (jobId != m_activeJobId) {
        return;
    }
    m_partialText = text;
    emit changed();
}

void AiCompanion::onManagerCompleted(quint64 jobId, const QString &text, bool cancelled)
{
    if (jobId != m_activeJobId) {
        return;
    }
    finishBusy();
    if (cancelled) {
        emit changed();
        return;
    }
    setStatus(QStringLiteral("On-device AI reply ready."));
    emit generationFinished(text.trimmed());
    emit changed();
}

void AiCompanion::onManagerFailed(quint64 jobId, const QString &error)
{
    if (jobId != m_activeJobId) {
        return;
    }
    finishBusy();
    setStatus(QStringLiteral("AI model error: %1").arg(error));
    emit generationFailed(error);
    emit changed();
}

#include "AiCompanion.moc"

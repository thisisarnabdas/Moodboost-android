// SPDX-License-Identifier: GPL-3.0-or-later
#include "AiCompanion.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QCryptographicHash>
#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

#include <llama.h>

namespace {

std::once_flag g_backendInitOnce;

void ensureBackendInitialized() {
    std::call_once(g_backendInitOnce, []() { llama_backend_init(); });
}

// Total physical RAM in MB, or -1 when detection is unavailable (callers
// then allow the model rather than blocking on a missing signal).
qint64 detectTotalRamMbImpl() {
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
    return -1;
}

// Current llama.cpp batch/decode API (llama_batch_get_one/llama_decode are
// deprecated upstream). RAII over llama_batch_ext: tokens are added with
// absolute positions, output logits only on the last token of the batch.
struct DecodeBatch {
    llama_batch_ext *ext = nullptr;

    DecodeBatch(llama_context *ctx, llama_token *toks, int32_t n, int32_t posBase) {
        ext = llama_batch_ext_init(ctx);
        if (!ext) {
            return;
        }
        for (int32_t i = 0; i < n; ++i) {
            const int32_t idx = llama_batch_ext_add_token(ext, 0, toks[i]);
            if (idx < 0) {
                llama_batch_ext_free(ext);
                ext = nullptr;
                return;
            }
            llama_pos pos = static_cast<llama_pos>(posBase + i);
            if (!llama_batch_ext_set_pos(ext, idx, &pos)) {
                llama_batch_ext_free(ext);
                ext = nullptr;
                return;
            }
            llama_batch_ext_set_output_logits(ext, idx, i == n - 1);
        }
    }
    ~DecodeBatch() {
        if (ext) {
            llama_batch_ext_free(ext);
        }
    }
    DecodeBatch(const DecodeBatch &) = delete;
    DecodeBatch &operator=(const DecodeBatch &) = delete;

    int32_t decode(llama_context *ctx) {
        if (!ext) {
            return -1;
        }
        return llama_process(ctx, LLAMA_PROCESS_TYPE_DECODE, ext);
    }
};

} // namespace

// ---------------------------------------------------------------------------
// AIWorker: runs on a dedicated QThread. Generation logic adapted from the
// desktop app's AIService worker (llama.cpp b13023 API), minus GBNF.
// ---------------------------------------------------------------------------
class AIWorker : public QObject {
    Q_OBJECT
public:
    explicit AIWorker(std::atomic<bool> *cancelFlag, QObject *parent = nullptr)
        : QObject(parent)
        , m_cancelFlag(cancelFlag) {}

    ~AIWorker() override { unloadModel(); }

public slots:
    void runInference(const QString &modelPath, const QString &promptText, int maxNewTokens) {
        if (m_cancelFlag && m_cancelFlag->load()) {
            return;
        }
        ensureBackendInitialized();
        if (!ensureModelLoaded(modelPath)) {
            emit failed(QStringLiteral("Could not load the AI model file. It may be incomplete or not supported on this device."));
            return;
        }
        llama_memory_clear(llama_get_memory(m_ctx), true);

        const llama_vocab *vocab = llama_model_get_vocab(m_model);
        if (!vocab) {
            emit failed(QStringLiteral("Model vocabulary unavailable."));
            return;
        }

        const QByteArray promptUtf8 = promptText.toUtf8();
        const int32_t needed = -llama_tokenize(vocab, promptUtf8.constData(),
                                               static_cast<int32_t>(promptUtf8.size()),
                                               nullptr, 0, true, true);
        if (needed <= 0) {
            emit failed(QStringLiteral("Could not tokenize the prompt."));
            return;
        }
        std::vector<llama_token> tokens(static_cast<std::size_t>(needed));
        const int32_t nPrompt = llama_tokenize(vocab, promptUtf8.constData(),
                                               static_cast<int32_t>(promptUtf8.size()),
                                               tokens.data(), static_cast<int32_t>(tokens.size()),
                                               true, true);
        if (nPrompt <= 0) {
            emit failed(QStringLiteral("Prompt tokenization returned no tokens."));
            return;
        }
        tokens.resize(static_cast<std::size_t>(nPrompt));

        const int32_t ctxLimit = 2048;
        const int32_t maxPromptAllowed = std::max<int32_t>(256, ctxLimit - maxNewTokens - 8);
        if (static_cast<int32_t>(tokens.size()) > maxPromptAllowed) {
            tokens.erase(tokens.begin(), tokens.end() - maxPromptAllowed);
        }

        constexpr int32_t kBatch = 512;
        for (int32_t pos = 0; pos < static_cast<int32_t>(tokens.size()); pos += kBatch) {
            if (m_cancelFlag && m_cancelFlag->load()) {
                llama_memory_clear(llama_get_memory(m_ctx), true);
                return;
            }
            const int32_t chunk = std::min<int32_t>(kBatch, static_cast<int32_t>(tokens.size()) - pos);
            DecodeBatch batch(m_ctx, tokens.data() + pos, chunk, pos);
            if (batch.decode(m_ctx) != 0) {
                emit failed(QStringLiteral("Model failed while reading the conversation."));
                return;
            }
        }

        llama_sampler *chain = llama_sampler_chain_init(llama_sampler_chain_default_params());
        llama_sampler_chain_add(chain, llama_sampler_init_penalties(
                                           llama_vocab_n_tokens(vocab), 64, 1.10f, 0.0f, 0.0f));
        llama_sampler_chain_add(chain, llama_sampler_init_top_p(0.90f, 1));
        llama_sampler_chain_add(chain, llama_sampler_init_temp(0.70f));
        llama_sampler_chain_add(chain, llama_sampler_init_dist(QRandomGenerator::global()->generate()));

        QByteArray generated;
        for (int step = 0; step < maxNewTokens; ++step) {
            if (m_cancelFlag && m_cancelFlag->load()) {
                llama_sampler_free(chain);
                llama_memory_clear(llama_get_memory(m_ctx), true);
                return;
            }
            llama_token token = llama_sampler_sample(chain, m_ctx, -1);
            if (llama_vocab_is_eog(vocab, token)) {
                break;
            }
            char buf[256]{};
            int32_t pieceLen = llama_token_to_piece(vocab, token, buf, sizeof(buf), 0, false);
            if (pieceLen < 0) {
                std::vector<char> big(static_cast<std::size_t>(-pieceLen));
                pieceLen = llama_token_to_piece(vocab, token, big.data(), static_cast<int32_t>(big.size()), 0, false);
                if (pieceLen > 0) {
                    generated.append(big.data(), static_cast<qsizetype>(pieceLen));
                }
            } else if (pieceLen > 0) {
                generated.append(buf, static_cast<qsizetype>(
                                          std::min<int32_t>(pieceLen, static_cast<int32_t>(sizeof(buf)))));
            }
            if (generated.endsWith("<|im_end|>")) {
                generated.chop(10);
                break;
            }
            if (generated.endsWith("<|end_of_text|>")) {
                generated.chop(15);
                break;
            }
            emit partialText(QString::fromUtf8(generated));
            DecodeBatch nextBatch(m_ctx, &token, 1, static_cast<int32_t>(tokens.size()) + step);
            if (nextBatch.decode(m_ctx) != 0) {
                break;
            }
        }
        llama_sampler_free(chain);
        emit completed(QString::fromUtf8(generated));
    }

    void clearAndUnload() {
        if (m_ctx) {
            llama_memory_clear(llama_get_memory(m_ctx), true);
        }
        unloadModel();
        emit modelLoaded(false);
    }

signals:
    void partialText(const QString &text);
    void completed(const QString &text);
    void failed(const QString &error);
    void modelLoaded(bool loaded);

private:
    bool ensureModelLoaded(const QString &modelPath) {
        if (m_model && m_ctx && m_loadedPath == modelPath) {
            return true;
        }
        unloadModel();
        if (!QFileInfo::exists(modelPath)) {
            return false;
        }
        ensureBackendInitialized();
        llama_model_params mp = llama_model_default_params();
        m_model = llama_model_load_from_file(modelPath.toUtf8().constData(), mp);
        if (!m_model) {
            return false;
        }
        llama_context_params cp = llama_context_default_params();
        cp.n_ctx = 2048;
        cp.n_batch = 512;
        const int hw = std::clamp(QThread::idealThreadCount() - 1, 1, 4);
        cp.n_threads = hw;
        cp.n_threads_batch = hw;
        m_ctx = llama_init_from_model(m_model, cp);
        if (!m_ctx) {
            llama_model_free(m_model);
            m_model = nullptr;
            return false;
        }
        m_loadedPath = modelPath;
        emit modelLoaded(true);
        return true;
    }

    void unloadModel() {
        if (m_ctx) {
            llama_free(m_ctx);
            m_ctx = nullptr;
        }
        if (m_model) {
            llama_model_free(m_model);
            m_model = nullptr;
        }
        m_loadedPath.clear();
    }

    std::atomic<bool> *m_cancelFlag = nullptr;
    llama_model *m_model = nullptr;
    llama_context *m_ctx = nullptr;
    QString m_loadedPath;
};

// ---------------------------------------------------------------------------
// AiCompanion facade
// ---------------------------------------------------------------------------

AiCompanion::AiCompanion(QObject *parent)
    : QObject(parent) {
    m_worker = new AIWorker(&m_cancelFlag);
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &AIWorker::partialText, this, &AiCompanion::onWorkerPartial);
    connect(m_worker, &AIWorker::completed, this, &AiCompanion::onWorkerCompleted);
    connect(m_worker, &AIWorker::failed, this, &AiCompanion::onWorkerFailed);
    connect(m_worker, &AIWorker::modelLoaded, this, &AiCompanion::onWorkerModelLoaded);
    m_thread.start();

    m_generationTimer.setSingleShot(true);
    m_generationTimer.setInterval(180 * 1000); // fail closed after 180s, like desktop
    connect(&m_generationTimer, &QTimer::timeout, this, &AiCompanion::onGenerationTimeout);
    m_inactivityTimer.setSingleShot(true);
    m_inactivityTimer.setInterval(10 * 60 * 1000);
    connect(&m_inactivityTimer, &QTimer::timeout, this, [this]() {
        QMetaObject::invokeMethod(m_worker, "clearAndUnload", Qt::QueuedConnection);
    });

    loadProfiles();
    refreshProfiles();
    if (activeDownloaded() && ramInsufficientForActive()) {
        setStatus(QStringLiteral("This phone does not have enough RAM for the on-device model, so the companion is using prepared replies only. Safety replies still work."));
    } else if (activeDownloaded()) {
        setStatus(QStringLiteral("AI model downloaded, it loads on first use, fully offline."));
    } else {
        // Resume an interrupted download (e.g. app was closed/killed
        // mid-download): the .part file persists in AppDataLocation.
        const Profile *active = findProfile(m_activeProfileId);
        if (active && hasPartialDownload(*active)) {
            QTimer::singleShot(1500, this, [this]() { downloadProfile(m_activeProfileId); });
        }
    }
}

AiCompanion::~AiCompanion() {
    cancelDownload();
    m_cancelFlag.store(true);
    m_thread.quit();
    m_thread.wait(3000);
}

void AiCompanion::loadProfiles() {
    QFile f(QStringLiteral(":/data/ai_models.json"));
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("profiles")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        Profile p;
        p.id = o.value(QStringLiteral("id")).toString();
        p.name = o.value(QStringLiteral("name")).toString();
        p.filename = o.value(QStringLiteral("filename")).toString();
        p.url = o.value(QStringLiteral("url")).toString();
        p.sizeBytes = o.value(QStringLiteral("size_bytes")).toVariant().toLongLong();
        p.ramMb = o.value(QStringLiteral("ram_mb_approx")).toInt();
        p.minRamMb = o.value(QStringLiteral("min_ram_mb")).toVariant().toLongLong();
        if (p.minRamMb <= 0) {
            p.minRamMb = p.ramMb;
        }
        p.sha256 = o.value(QStringLiteral("sha256")).toString();
        p.useNoThink = o.value(QStringLiteral("use_no_think")).toBool();
        p.description = o.value(QStringLiteral("description")).toString();
        if (!p.id.isEmpty() && !p.filename.isEmpty()) {
            m_profilesAll.append(p);
        }
    }
    if (findProfile(m_activeProfileId) == nullptr && !m_profilesAll.isEmpty()) {
        m_activeProfileId = m_profilesAll.first().id;
    }
}

QString AiCompanion::modelsDir() const {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/models");
}

QString AiCompanion::pathForProfile(const Profile &p) const {
    return modelsDir() + QLatin1Char('/') + p.filename;
}

const AiCompanion::Profile *AiCompanion::findProfile(const QString &id) const {
    for (const Profile &p : m_profilesAll) {
        if (p.id == id) {
            return &p;
        }
    }
    return nullptr;
}

bool AiCompanion::isProfileDownloaded(const QString &id) const {
    const Profile *p = findProfile(id);
    if (!p) {
        return false;
    }
    const QString path = pathForProfile(*p);
    const QFileInfo info(path);
    if (!info.exists() || info.size() <= 0) {
        return false;
    }
    return p->sizeBytes <= 0 || info.size() == p->sizeBytes;
}

bool AiCompanion::activeDownloaded() const {
    return isProfileDownloaded(m_activeProfileId);
}

QString AiCompanion::activeModelPath() const {
    const Profile *p = findProfile(m_activeProfileId);
    return p ? pathForProfile(*p) : QString();
}

bool AiCompanion::activeUseNoThink() const {
    const Profile *p = findProfile(m_activeProfileId);
    return p && p->useNoThink;
}

qint64 AiCompanion::detectTotalRamMb() {
    return detectTotalRamMbImpl();
}

bool AiCompanion::ramInsufficientForActive() const {
    const Profile *p = findProfile(m_activeProfileId);
    if (!p || p->minRamMb <= 0) {
        return false;
    }
    const qint64 total = detectTotalRamMbImpl();
    return total >= 0 && total < p->minRamMb;
}

bool AiCompanion::isReady() const {
    // Weak-device gate (like desktop dispatchToWorker): below the
    // profile's minimum RAM the model never starts; templates-only mode.
    return activeDownloaded() && !ramInsufficientForActive();
}

void AiCompanion::refreshProfiles() {
    m_profiles.clear();
    for (const Profile &p : m_profilesAll) {
        m_profiles.append(QVariantMap{
            {QStringLiteral("id"), p.id},
            {QStringLiteral("name"), p.name},
            {QStringLiteral("description"), p.description},
            {QStringLiteral("filename"), p.filename},
            {QStringLiteral("sizeMB"), p.sizeBytes > 0 ? QString::number(p.sizeBytes / (1024 * 1024)) + QStringLiteral(" MB") : QStringLiteral("~1 GB")},
            {QStringLiteral("ramMB"), p.ramMb},
            {QStringLiteral("minRamMB"), p.minRamMb},
            {QStringLiteral("downloaded"), isProfileDownloaded(p.id)},
            {QStringLiteral("active"), p.id == m_activeProfileId},
        });
    }
    emit changed();
}

void AiCompanion::setStatus(const QString &text) {
    m_statusText = text;
    emit changed();
}

void AiCompanion::selectProfile(const QString &id) {
    if (!findProfile(id) || (!m_downloading && m_busy)) {
        if (m_busy) {
            setStatus(QStringLiteral("Wait for the current reply to finish before switching models."));
        }
        return;
    }
    if (m_activeProfileId != id) {
        m_activeProfileId = id;
        // Loaded model (if any) belongs to the old profile: unload it.
        m_cancelFlag.store(true);
        QMetaObject::invokeMethod(m_worker, "clearAndUnload", Qt::QueuedConnection);
        m_cancelFlag.store(false);
        refreshProfiles();
    }
    const Profile *p = findProfile(id);
    if (p) {
        if (activeDownloaded() && ramInsufficientForActive()) {
            setStatus(QStringLiteral("This phone has less than %1 GB RAM, so the companion is using prepared replies only. Safety replies still work.")
                          .arg(QString::number(p->minRamMb / 1024.0, 'f', 1)));
        } else {
            setStatus(activeDownloaded()
                          ? QStringLiteral("%1 is ready. It will load the first time you chat, fully offline.").arg(p->name)
                          : QStringLiteral("%1 not downloaded yet (~%2 MB). Downloads once over Wi-Fi; chat is then offline forever.")
                                .arg(p->name, QString::number(p->sizeBytes / (1024 * 1024))));
        }
    }
    refreshProfiles();
}

// ---- Download -------------------------------------------------------------

QString AiCompanion::computeFileSha256(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!f.atEnd()) {
        hash.addData(f.read(1024 * 1024));
    }
    return QString::fromLatin1(hash.result().toHex());
}

void AiCompanion::downloadProfile(const QString &id) {
    const Profile *p = findProfile(id);
    if (!p || m_downloading) {
        return;
    }
    if (isProfileDownloaded(id)) {
        selectProfile(id);
        setStatus(QStringLiteral("%1 is already downloaded.").arg(p->name));
        return;
    }
    QDir().mkpath(modelsDir());
    // Large models download as parallel Range segments for speed;
    // small/unknown sizes use the single-stream resumable path.
    if (!m_forceSingle && p->sizeBytes >= 32 * 1024 * 1024) {
        startParallelDownload(p);
        return;
    }
    startSingleDownload(p);
}

void AiCompanion::startSingleDownload(const Profile *p) {
    const QString partPath = pathForProfile(*p) + QStringLiteral(".part");
    // Resume support: keep any existing .part bytes and ask the server
    // for the remainder (Range). Survives app shutdown/crash because
    // the .part file lives in AppDataLocation.
    qint64 resumeOffset = 0;
    if (QFileInfo::exists(partPath)) {
        const qint64 existing = QFileInfo(partPath).size();
        if (existing > 0 && (p->sizeBytes <= 0 || existing <= p->sizeBytes)) {
            resumeOffset = existing;
        }
    }
    m_resumeOffset = resumeOffset;
    m_partFile.setFileName(partPath);
    const QIODevice::OpenMode mode = (resumeOffset > 0) ? QIODevice::Append : QIODevice::WriteOnly;
    if (!m_partFile.open(mode)) {
        setStatus(QStringLiteral("Could not create the model file on this device."));
        return;
    }
    QNetworkRequest req(QUrl(p->url));
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("MoodboostAndroid/1.0"));
    if (resumeOffset > 0) {
        req.setRawHeader("Range", QStringLiteral("bytes=%1-").arg(resumeOffset).toUtf8());
    }
    req.setTransferTimeout(60000);
    m_reply = m_net.get(req);
    m_downloading = true;
    m_downloadingId = p->id;
    m_downloadingExpected = p->sizeBytes;
    m_downloadReceived = resumeOffset;
    m_downloadTotal = p->sizeBytes;
    m_downloadProgress = (p->sizeBytes > 0) ? static_cast<double>(resumeOffset) / static_cast<double>(p->sizeBytes) : -1.0;
    if (resumeOffset > 0) {
        setStatus(QStringLiteral("Resuming download of %1 (%2 of %3 MB)… keep the app open.")
                      .arg(p->name,
                           QString::number(resumeOffset / (1024 * 1024)),
                           QString::number(p->sizeBytes / (1024 * 1024))));
    } else {
        setStatus(QStringLiteral("Downloading %1 (%2 MB)… keep the app open.").arg(p->name, QString::number(p->sizeBytes / (1024 * 1024))));
    }
    // If the server ignores Range and replies 200, restart from zero
    // instead of appending a second copy of the file.
    connect(m_reply, &QNetworkReply::metaDataChanged, this, [this]() {
        if (!m_reply || m_resumeOffset == 0) {
            return;
        }
        const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 200) {
            m_partFile.close();
            m_partFile.open(QIODevice::WriteOnly);
            m_resumeOffset = 0;
            m_downloadReceived = 0;
        }
    });
    connect(m_reply, &QNetworkReply::readyRead, this, [this]() {
        if (m_reply) {
            m_partFile.write(m_reply->readAll());
        }
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        // received counts only this reply; add the resumed offset.
        const qint64 effectiveReceived = m_resumeOffset + received;
        m_downloadReceived = effectiveReceived;
        // Fall back to the known model size when the server/CDN does
        // not report a total (chunked responses report -1), so the UI
        // still gets a real percentage instead of indeterminate.
        const qint64 denom = (total > 0) ? (m_resumeOffset + total) : m_downloadingExpected;
        m_downloadTotal = denom;
        if (denom > 0) {
            m_downloadProgress = qMin(1.0, static_cast<double>(effectiveReceived) / static_cast<double>(denom));
        } else {
            m_downloadProgress = -1.0;
        }
        emit changed();
    });
    connect(m_reply, &QNetworkReply::finished, this, &AiCompanion::onDownloadFinished);
}

QString AiCompanion::segmentPathFor(const Profile &p, int idx) const {
    return pathForProfile(p) + QStringLiteral(".part%1").arg(idx);
}

bool AiCompanion::hasPartialDownload(const Profile &p) const {
    if (QFileInfo(pathForProfile(p) + QStringLiteral(".part")).size() > 0) {
        return true;
    }
    for (int i = 0; i < 4; ++i) {
        if (QFileInfo(segmentPathFor(p, i)).size() > 0) {
            return true;
        }
    }
    return false;
}

void AiCompanion::closeSegmentFiles(bool deleteObjects) {
    for (QFile *f : m_segFiles) {
        if (f) {
            f->close();
            if (deleteObjects) {
                delete f;
            }
        }
    }
    m_segFiles.clear();
}

void AiCompanion::updateParallelProgress() {
    qint64 received = 0;
    for (qint64 v : m_segReceived) {
        received += v;
    }
    m_downloadReceived = received;
    m_downloadTotal = m_downloadingExpected;
    m_downloadProgress = (m_downloadingExpected > 0)
                             ? qMin(1.0, static_cast<double>(received) / static_cast<double>(m_downloadingExpected))
                             : -1.0;
}

void AiCompanion::startParallelDownload(const Profile *p) {
    m_forceSingle = false;
    const qint64 total = p->sizeBytes;
    const QString finalPath = pathForProfile(*p);
    const QString partPath = finalPath + QStringLiteral(".part");
    const int segCount = 4;
    const qint64 segLenBase = (total + segCount - 1) / segCount;

    // Migrate a legacy single-stream .part into segment 0 (best effort).
    if (QFileInfo::exists(partPath) && !QFileInfo::exists(segmentPathFor(*p, 0))) {
        QFile legacy(partPath);
        if (legacy.open(QIODevice::ReadOnly)) {
            QFile seg0(segmentPathFor(*p, 0));
            if (seg0.open(QIODevice::WriteOnly)) {
                qint64 remaining = qMin(QFileInfo(partPath).size(), segLenBase);
                while (remaining > 0) {
                    const QByteArray chunk = legacy.read(qMin<qint64>(remaining, 1024 * 1024));
                    if (chunk.isEmpty()) {
                        break;
                    }
                    seg0.write(chunk);
                    remaining -= chunk.size();
                }
                seg0.close();
            }
            legacy.close();
        }
        QFile::remove(partPath);
    }

    m_segStart.clear();
    m_segReceived.clear();
    m_segLength.clear();
    m_segReplies.clear();
    bool anyExisting = false;
    for (int i = 0; i < segCount; ++i) {
        const qint64 start = i * segLenBase;
        const qint64 len = qMin(segLenBase, total - start);
        const QString segPath = segmentPathFor(*p, i);
        qint64 existing = QFileInfo(segPath).size();
        if (existing > len) {
            QFile::remove(segPath);
            existing = 0;
        }
        auto *file = new QFile(segPath, this);
        if (!file->open(existing > 0 ? QIODevice::Append : QIODevice::WriteOnly)) {
            delete file;
            closeSegmentFiles(true);
            setStatus(QStringLiteral("Could not create the model file on this device."));
            emit changed();
            return;
        }
        m_segFiles.append(file);
        m_segStart.append(start);
        m_segLength.append(len);
        m_segReceived.append(existing);
        if (existing > 0) {
            anyExisting = true;
        }
    }

    m_parallel = true;
    m_downloading = true;
    m_downloadingId = p->id;
    m_downloadingExpected = total;
    m_resumeOffset = 0;
    updateParallelProgress();
    if (anyExisting) {
        setStatus(QStringLiteral("Resuming download of %1 (%2 of %3 MB)… keep the app open.")
                      .arg(p->name,
                           QString::number(m_downloadReceived / (1024 * 1024)),
                           QString::number(total / (1024 * 1024))));
    } else {
        setStatus(QStringLiteral("Downloading %1 (%2 MB)… keep the app open.").arg(p->name, QString::number(total / (1024 * 1024))));
    }
    emit changed();

    bool allComplete = true;
    for (int i = 0; i < segCount; ++i) {
        if (m_segReceived.at(i) < m_segLength.at(i)) {
            allComplete = false;
            break;
        }
    }
    if (allComplete) {
        closeSegmentFiles(true);
        if (assembleSegments(p, partPath)) {
            m_parallel = false;
            m_downloading = false;
            m_downloadProgress = -1.0;
            m_downloadReceived = 0;
            m_downloadTotal = 0;
            verifyAndInstallPart(p, partPath);
        } else {
            m_parallel = false;
            m_downloading = false;
            setStatus(QStringLiteral("Could not assemble the downloaded model. Tap Download to try again."));
            emit changed();
        }
        return;
    }

    for (int i = 0; i < segCount; ++i) {
        if (m_segReceived.at(i) >= m_segLength.at(i)) {
            continue;
        }
        const qint64 from = m_segStart.at(i) + m_segReceived.at(i);
        const qint64 to = m_segStart.at(i) + m_segLength.at(i) - 1;
        QNetworkRequest req(QUrl(p->url));
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("MoodboostAndroid/1.0"));
        req.setRawHeader("Range", QStringLiteral("bytes=%1-%2").arg(from).arg(to).toUtf8());
        req.setTransferTimeout(60000);
        QNetworkReply *reply = m_net.get(req);
        m_segReplies.append(reply);
        connect(reply, &QNetworkReply::readyRead, this, [this, reply, i]() {
            const QByteArray data = reply->readAll();
            if (data.isEmpty() || i >= m_segFiles.size()) {
                return;
            }
            m_segFiles.at(i)->write(data);
            m_segReceived[i] += data.size();
            updateParallelProgress();
            emit changed();
        });
        connect(reply, &QNetworkReply::metaDataChanged, this, [this, reply, p]() {
            if (!m_parallel || !reply) {
                return;
            }
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 200) {
                // Server ignored Range: abandon segments, fall back
                // to the single-stream resumable download.
                m_forceSingle = true;
                for (QNetworkReply *r : m_segReplies) {
                    disconnect(r, nullptr, this, nullptr);
                    r->abort();
                    r->deleteLater();
                }
                m_segReplies.clear();
                closeSegmentFiles(true);
                for (int k = 0; k < m_segStart.size(); ++k) {
                    QFile::remove(segmentPathFor(*p, k));
                }
                m_parallel = false;
                m_downloading = false;
                startSingleDownload(p);
            }
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply]() { onSegmentFinished(reply); });
    }
}

void AiCompanion::onSegmentFinished(QNetworkReply *reply) {
    const int idx = m_segReplies.indexOf(reply);
    if (idx < 0) {
        return;
    }
    m_segReplies.remove(idx);
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool ok = (reply->error() == QNetworkReply::NoError) && (status == 206 || status == 200);
    reply->deleteLater();
    if (!m_parallel) {
        return;
    }
    const Profile *p = findProfile(m_downloadingId);
    if (!p) {
        closeSegmentFiles(true);
        m_parallel = false;
        m_downloading = false;
        emit changed();
        return;
    }
    const bool segComplete = (idx < m_segReceived.size() && m_segReceived.at(idx) >= m_segLength.at(idx));
    if (!ok || !segComplete) {
        // Keep segment files so the next attempt resumes per segment.
        for (QNetworkReply *r : m_segReplies) {
            disconnect(r, nullptr, this, nullptr);
            r->abort();
            r->deleteLater();
        }
        m_segReplies.clear();
        qint64 saved = 0;
        for (qint64 v : m_segReceived) {
            saved += v;
        }
        closeSegmentFiles(true);
        m_parallel = false;
        m_downloading = false;
        m_downloadProgress = -1.0;
        m_downloadReceived = 0;
        m_downloadTotal = 0;
        setStatus(QStringLiteral("Download failed. Please check your connection and try again — it will resume where it left off (%1 MB saved).")
                      .arg(QString::number(saved / (1024 * 1024))));
        emit changed();
        return;
    }
    if (idx < m_segFiles.size() && m_segFiles.at(idx)) {
        m_segFiles.at(idx)->close();
    }
    if (!m_segReplies.isEmpty()) {
        return;
    }
    for (int i = 0; i < m_segReceived.size(); ++i) {
        if (m_segReceived.at(i) < m_segLength.at(i)) {
            return; // a sibling is still in flight (should not happen)
        }
    }
    const QString partPath = pathForProfile(*p) + QStringLiteral(".part");
    closeSegmentFiles(true);
    m_parallel = false;
    m_downloading = false;
    m_downloadProgress = -1.0;
    m_downloadReceived = 0;
    m_downloadTotal = 0;
    if (assembleSegments(p, partPath)) {
        verifyAndInstallPart(p, partPath);
    } else {
        setStatus(QStringLiteral("Could not assemble the downloaded model. Tap Download to try again."));
        emit changed();
    }
}

bool AiCompanion::assembleSegments(const Profile *p, const QString &partPath) {
    QFile out(partPath);
    if (!out.open(QIODevice::WriteOnly)) {
        return false;
    }
    for (int i = 0; i < m_segLength.size(); ++i) {
        QFile in(segmentPathFor(*p, i));
        if (!in.open(QIODevice::ReadOnly)) {
            out.close();
            return false;
        }
        while (!in.atEnd()) {
            const QByteArray chunk = in.read(1024 * 1024);
            if (chunk.isEmpty() || out.write(chunk) != chunk.size()) {
                in.close();
                out.close();
                return false;
            }
        }
        in.close();
    }
    out.close();
    for (int i = 0; i < m_segLength.size(); ++i) {
        QFile::remove(segmentPathFor(*p, i));
    }
    return true;
}

void AiCompanion::verifyAndInstallPart(const Profile *p, const QString &partPath) {
    const QString finalPath = pathForProfile(*p);
    const qint64 size = QFileInfo(partPath).size();
    if (m_downloadingExpected > 0 && size != m_downloadingExpected) {
        if (size > m_downloadingExpected) {
            // Oversized/corrupt partial cannot be resumed safely.
            QFile::remove(partPath);
        }
        setStatus(QStringLiteral("Download was incomplete (%1 of %2 MB). Tap Download to resume where you left off.")
                      .arg(QString::number(size / (1024 * 1024)), QString::number(m_downloadingExpected / (1024 * 1024))));
        emit changed();
        return;
    }
    if (!p->sha256.isEmpty()) {
        setStatus(QStringLiteral("Verifying the model file…"));
        const QString actual = computeFileSha256(partPath);
        if (actual.compare(p->sha256, Qt::CaseInsensitive) != 0) {
            QFile::remove(partPath);
            setStatus(QStringLiteral("The downloaded model failed its integrity check and was discarded. Please retry."));
            emit changed();
            return;
        }
    }
    QFile::remove(finalPath);
    if (!QFile::rename(partPath, finalPath)) {
        setStatus(QStringLiteral("Could not save the model on this device."));
        emit changed();
        return;
    }
    refreshProfiles();
    setStatus(QStringLiteral("%1 downloaded and verified. Chat now runs fully on this device.").arg(p->name));
    emit changed();
}

void AiCompanion::cancelDownload() {
    if (m_parallel) {
        for (QNetworkReply *r : m_segReplies) {
            disconnect(r, nullptr, this, nullptr);
            r->abort();
            r->deleteLater();
        }
        m_segReplies.clear();
        qint64 saved = 0;
        for (qint64 v : m_segReceived) {
            saved += v;
        }
        closeSegmentFiles(true);
        m_parallel = false;
        m_downloading = false;
        m_downloadProgress = -1.0;
        m_downloadReceived = 0;
        m_downloadTotal = 0;
        m_resumeOffset = 0;
        setStatus(QStringLiteral("Download cancelled. Tap Download to resume where you left off (%1 MB saved).")
                      .arg(QString::number(saved / (1024 * 1024))));
        emit changed();
        return;
    }
    if (m_reply) {
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    if (m_partFile.isOpen()) {
        m_partFile.close();
    }
    m_downloading = false;
    m_downloadProgress = -1.0;
    m_downloadReceived = 0;
    m_downloadTotal = 0;
    m_resumeOffset = 0;
    emit changed();
}

void AiCompanion::onDownloadFinished() {
    QNetworkReply *reply = m_reply;
    m_reply = nullptr;
    m_downloading = false;
    m_downloadProgress = -1.0;
    m_downloadReceived = 0;
    m_downloadTotal = 0;
    if (m_partFile.isOpen()) {
        m_partFile.close();
    }
    const Profile *p = findProfile(m_downloadingId);
    const QString partPath = pathForProfile(*p) + QStringLiteral(".part");

    const int httpStatus = reply ? reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() : 0;
    const qint64 sizeOnFinish = QFileInfo(partPath).size();
    // 416: a resumed request for a .part that already holds the whole
    // file (app closed after the last byte, before rename/verify).
    const bool complete416 = (httpStatus == 416 && m_downloadingExpected > 0
                              && sizeOnFinish == m_downloadingExpected);
    const bool wasAborted = reply && reply->error() == QNetworkReply::OperationCanceledError;
    m_resumeOffset = 0;
    if (!reply || (reply->error() != QNetworkReply::NoError && !complete416)) {
        // Keep the .part file so the next attempt resumes (Range)
        // instead of starting over.
        if (wasAborted) {
            setStatus(QStringLiteral("Download cancelled. Tap Download to resume where you left off (%1 MB saved).")
                          .arg(QString::number(sizeOnFinish / (1024 * 1024))));
        } else {
            setStatus(QStringLiteral("Download failed. Please check your connection and try again — it will resume where it left off."));
        }
        if (reply) {
            reply->deleteLater();
        }
        emit changed();
        return;
    }
    reply->deleteLater();

    verifyAndInstallPart(p, partPath);
}

// ---- Generation -----------------------------------------------------------

void AiCompanion::unloadModel() {
    cancelGeneration();
    QMetaObject::invokeMethod(m_worker, "clearAndUnload", Qt::QueuedConnection);
}

bool AiCompanion::generateChat(const QString &chatmlPrompt, int maxTokens) {
    if (m_busy || !activeDownloaded()) {
        return false;
    }
    m_cancelFlag.store(false);
    m_busy = true;
    m_inactivityTimer.stop();
    m_generationTimer.start();
    m_partialText.clear();
    setStatus(QStringLiteral("Thinking on-device… (first reply loads the model, ~seconds)"));
    QMetaObject::invokeMethod(m_worker, "runInference", Qt::QueuedConnection,
                              Q_ARG(QString, activeModelPath()), Q_ARG(QString, chatmlPrompt),
                              Q_ARG(int, qBound(32, maxTokens, 512)));
    return true;
}

void AiCompanion::cancelGeneration() {
    m_generationTimer.stop();
    m_cancelFlag.store(true);
}

void AiCompanion::onGenerationTimeout() {
    if (!m_busy) {
        return;
    }
    m_cancelFlag.store(true);
    onWorkerFailed(QStringLiteral("Generation timed out after 180 seconds."));
}

void AiCompanion::onWorkerPartial(const QString &text) {
    m_partialText = text;
    emit changed();
}

void AiCompanion::onWorkerCompleted(const QString &text) {
    m_generationTimer.stop();
    m_inactivityTimer.start();
    m_busy = false;
    m_partialText.clear();
    setStatus(QStringLiteral("On-device AI reply ready."));
    emit generationFinished(text);
    emit changed();
}

void AiCompanion::onWorkerFailed(const QString &error) {
    m_generationTimer.stop();
    m_inactivityTimer.start();
    m_busy = false;
    m_partialText.clear();
    setStatus(QStringLiteral("AI model error: %1").arg(error));
    emit generationFailed(error);
    emit changed();
}

void AiCompanion::onWorkerModelLoaded(bool loadedFlag) {
    m_loaded = loadedFlag;
    emit changed();
}

#include "AiCompanion.moc"

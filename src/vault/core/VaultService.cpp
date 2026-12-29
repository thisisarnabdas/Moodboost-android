// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/VaultService.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(Q_OS_UNIX)
// Android deviation (documented in findings-A-inventory.md): POSIX headers for
// the explicit tmp+fsync+rename+dir-fsync atomic write below.
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace moodboost {

namespace {

constexpr int kSaveDebounceMs = 400;

QString defaultVaultFileName()
{
    return QStringLiteral("moodboost.jwe");
}

VaultStatus statusFromJwe(JweStatus status)
{
    switch (status) {
    case JweStatus::Ok:
        return VaultStatus::Ok;
    case JweStatus::IncorrectPassphrase:
        return VaultStatus::IncorrectPassphrase;
    case JweStatus::InvalidMetadata:
        return VaultStatus::InvalidMetadata;
    case JweStatus::IntegrityFailure:
        return VaultStatus::IntegrityFailure;
    case JweStatus::IoError:
        return VaultStatus::IoError;
    }
    return VaultStatus::StorageError;
}

int clampBackoffDelay(int consecutiveFailures)
{
    if (consecutiveFailures < 5) {
        return 0;
    }
    const int expShift = std::min(5, consecutiveFailures - 5);
    return std::min(30, 1 << expShift);
}

} // namespace

VaultService::VaultService(const QString& dataDir, QObject* parent)
    : QObject(parent)
    , m_dataDir(dataDir.trimmed().isEmpty()
                    ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                    : dataDir)
{
    QDir().mkpath(m_dataDir);
    m_store.setChangeCallback([this]() { onStoreChanged(); });
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(kSaveDebounceMs);
    connect(&m_saveWatcher, &QFutureWatcher<void>::finished,
            this, &VaultService::onAsyncSaveFinished);
    connect(&m_saveTimer, &QTimer::timeout, this, [this]() {
        // Keep PBKDF2/AES work off the GUI thread. Synchronous callers
        // (lock, backup, passphrase change, destruction) still flush inline
        // and serialize against this worker via m_saveMutex.
        if (m_asyncSaveRunning) {
            m_asyncSavePending = true;
            return;
        }
        bool hasPending = false;
        {
            QMutexLocker locker(&m_stateMutex);
            hasPending = m_dirty && m_store.isOpen() && !m_activePassphrase.empty();
        }
        if (!hasPending) {
            return;
        }
        m_asyncSaveRunning = true;
        m_asyncSavePending = false;
        m_saveWatcher.setFuture(QtConcurrent::run([this]() {
            (void)flushPendingSave(nullptr);
        }));
    });
}

VaultService::~VaultService()
{
    m_saveTimer.stop();
    if (m_saveWatcher.isRunning()) {
        m_saveWatcher.waitForFinished();
    }
    lockVault();
}

void VaultService::onAsyncSaveFinished()
{
    m_asyncSaveRunning = false;
    if (m_asyncSavePending) {
        m_asyncSavePending = false;
        if (isUnlocked()) {
            m_saveTimer.start();
        }
    }
}

QString VaultService::vaultFilePath() const
{
    QMutexLocker locker(&m_stateMutex);
    if (!m_customVaultPath.isEmpty()) {
        return m_customVaultPath;
    }
    return QDir(m_dataDir).filePath(defaultVaultFileName());
}

void VaultService::setVaultFilePath(const QString& jweFilePath)
{
    lockVault();
    const QString cleaned = jweFilePath.trimmed().isEmpty()
                                ? QString()
                                : QDir::cleanPath(QFileInfo(jweFilePath.trimmed()).absoluteFilePath());
    const QString defaultPath = QDir::cleanPath(QDir(m_dataDir).filePath(defaultVaultFileName()));
    {
        QMutexLocker locker(&m_stateMutex);
        if (cleaned.isEmpty() || cleaned.compare(defaultPath, Qt::CaseInsensitive) == 0) {
            m_customVaultPath.clear();
        } else {
            m_customVaultPath = cleaned;
        }
        m_consecutiveFailures = 0;
        m_backoffUntilUtcMs = 0;
        m_uiPrefs = {};
        ++m_vaultGeneration;
    }
}

void VaultService::resetToDefaultVault()
{
    setVaultFilePath(QString());
}

QStringList VaultService::recentVaultPaths() const
{
    QStringList out;
    const QString recFile = QDir(m_dataDir).filePath(QStringLiteral("recent_vaults.json"));
    QFile f(recFile);
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        if (doc.isArray()) {
            for (const QJsonValue& v : doc.array()) {
                const QString p = QDir::cleanPath(v.toString().trimmed());
                if (!p.isEmpty() && QFileInfo::exists(p) && !out.contains(p, Qt::CaseInsensitive)) {
                    out.append(p);
                }
            }
        }
    }
    const QString defaultVault = QDir::cleanPath(QDir(m_dataDir).filePath(defaultVaultFileName()));
    if (QFileInfo::exists(defaultVault) && !out.contains(defaultVault, Qt::CaseInsensitive)) {
        out.append(defaultVault);
    }
    return out;
}

void VaultService::recordRecentVault(const QString& jweFilePath) const
{
    const QString clean = QDir::cleanPath(QFileInfo(jweFilePath).absoluteFilePath());
    if (clean.isEmpty() || !QFileInfo::exists(clean)) {
        return;
    }
    QStringList list = recentVaultPaths();
    for (int i = list.size() - 1; i >= 0; --i) {
        if (list[i].compare(clean, Qt::CaseInsensitive) == 0) {
            list.removeAt(i);
        }
    }
    list.prepend(clean);
    while (list.size() > 6) {
        list.removeLast();
    }

    QJsonArray arr;
    for (const QString& p : list) {
        arr.append(p);
    }
    QDir().mkpath(m_dataDir);
    // Android deviation: same atomic+fsync path as the vault file itself
    // (desktop used a bare QSaveFile here).
    (void)writeFileAtomically(QDir(m_dataDir).filePath(QStringLiteral("recent_vaults.json")),
                              QJsonDocument(arr).toJson(QJsonDocument::Compact), nullptr);
}

bool VaultService::vaultExists() const
{
    return QFileInfo::exists(vaultFilePath()) && QFileInfo(vaultFilePath()).isFile();
}

bool VaultService::isUnlocked() const noexcept
{
    QMutexLocker locker(&m_stateMutex);
    return m_store.isOpen() && !m_activePassphrase.empty();
}

VaultUiPrefs VaultService::readUiPrefs() const
{
    QMutexLocker locker(&m_stateMutex);
    if (m_store.isOpen()) {
        return m_uiPrefs;
    }
    QByteArray bytes;
    if (!readFileBounded(vaultFilePath(), bytes, nullptr)) {
        return {};
    }
    return JweVault::readUiPrefsFromBytes(bytes);
}

bool VaultService::updateUiPrefs(const VaultUiPrefs& prefs, QString* errorOut)
{
    const VaultUiPrefs sanitized = JweVault::uiPrefsFromJson(JweVault::uiPrefsToJson(prefs));
    {
        QMutexLocker locker(&m_stateMutex);
        if (m_store.isOpen()) {
            m_uiPrefs = sanitized;
        } else if (vaultExists()) {
            if (errorOut != nullptr) {
                *errorOut = QStringLiteral("Unlock the vault before changing its UI preferences.");
            }
            return false;
        }
    }
    if (isUnlocked()) {
        onStoreChanged();
    }
    emit uiPrefsChanged(sanitized);
    return true;
}

bool VaultService::readFileBounded(const QString& path, QByteArray& out, QString* errorOut)
{
    out.clear();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Unable to open the vault file.");
        }
        return false;
    }
    if (file.size() > JweVault::kMaxVaultFileBytes) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Vault file exceeds the supported size limit.");
        }
        return false;
    }
    out = file.readAll();
    if (out.isEmpty() && file.error() != QFileDevice::NoError) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Unable to read the vault file.");
        }
        return false;
    }
    return true;
}

bool VaultService::writeFileAtomically(const QString& path, const QByteArray& bytes, QString* errorOut)
{
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Unable to create the vault directory.");
        }
        return false;
    }
#if defined(Q_OS_UNIX)
    // Android deviation from desktop (which used QSaveFile): explicit
    // tmp-file (same directory, O_EXCL, mode 0600) + write + fsync(file) +
    // rename(2) over the target + fsync(directory). QSaveFile gives the
    // rename but does not fsync the containing directory, so on Android
    // (ext4/f2fs, abrupt power loss) the rename itself could be lost.
    // The on-disk format is unchanged.
    const QByteArray targetPath = QFile::encodeName(path);
    const QByteArray dirPath = QFile::encodeName(info.absolutePath());
    QByteArray tmpPath;
    int fd = -1;
    for (int attempt = 0; attempt < 16 && fd < 0; ++attempt) {
        std::uint8_t suffix[8] = {};
        CryptoUtils::fillRandomBytes(suffix, sizeof(suffix));
        tmpPath = targetPath + '.' + QByteArray(reinterpret_cast<const char*>(suffix), sizeof(suffix)).toHex()
                  + ".tmp";
        fd = ::open(tmpPath.constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0 && errno != EEXIST) {
            break;
        }
    }
    if (fd < 0) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Unable to open the vault file for writing.");
        }
        return false;
    }
    auto failAndUnlink = [&](const QString& message) {
        ::close(fd);
        ::unlink(tmpPath.constData());
        if (errorOut != nullptr) {
            *errorOut = message;
        }
        return false;
    };
    qsizetype written = 0;
    while (written < bytes.size()) {
        const ssize_t n = ::write(fd, bytes.constData() + written,
                                  static_cast<std::size_t>(bytes.size() - written));
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return failAndUnlink(QStringLiteral("Incomplete write to the vault file."));
        }
        written += n;
    }
    if (::fsync(fd) != 0) {
        return failAndUnlink(QStringLiteral("Unable to flush the vault file."));
    }
    if (::close(fd) != 0) {
        ::unlink(tmpPath.constData());
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Unable to flush the vault file.");
        }
        return false;
    }
    if (::rename(tmpPath.constData(), targetPath.constData()) != 0) {
        ::unlink(tmpPath.constData());
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Atomic vault file commit failed.");
        }
        return false;
    }
    const int dirFd = ::open(dirPath.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirFd < 0 || ::fsync(dirFd) != 0) {
        if (dirFd >= 0) {
            ::close(dirFd);
        }
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Atomic vault file commit failed.");
        }
        return false;
    }
    ::close(dirFd);
    return true;
#else
    QSaveFile saveFile(path);
    if (!saveFile.open(QIODevice::WriteOnly)) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Unable to open the vault file for writing.");
        }
        return false;
    }
    if (saveFile.write(bytes) != bytes.size()) {
        saveFile.cancelWriting();
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Incomplete write to the vault file.");
        }
        return false;
    }
    if (!saveFile.flush()) {
        saveFile.cancelWriting();
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Unable to flush the vault file.");
        }
        return false;
    }
    if (!saveFile.commit()) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Atomic vault file commit failed.");
        }
        return false;
    }
    return true;
#endif
}

void VaultService::onStoreChanged()
{
    {
        QMutexLocker locker(&m_stateMutex);
        if (!m_store.isOpen() || m_activePassphrase.empty()) {
            return;
        }
        m_dirty = true;
    }
    scheduleSaveTimer();
}

void VaultService::scheduleSaveTimer()
{
    if (QThread::currentThread() == thread()) {
        // Restart the single-shot timer so bursts of mutations (game scores,
        // profile settings, batch edits) coalesce into one encrypted save.
        m_saveTimer.start();
        return;
    }
    QMetaObject::invokeMethod(this, [this]() {
        QMutexLocker locker(&m_stateMutex);
        if (m_dirty && m_store.isOpen() && !m_activePassphrase.empty()) {
            m_saveTimer.start();
        }
    }, Qt::QueuedConnection);
}

bool VaultService::flushPendingSave(QString* errorOut)
{
    QMutexLocker saveLocker(&m_saveMutex);

    QJsonObject document;
    SecureByteBuffer passphrase;
    VaultUiPrefs uiPrefs;
    int iterations = JweVault::kDefaultIterations;
    QString path;
    quint64 generation = 0;
    {
        QMutexLocker locker(&m_stateMutex);
        if (!m_dirty || !m_store.isOpen() || m_activePassphrase.empty()) {
            return true;
        }
        document = m_store.document();
        passphrase = m_activePassphrase;
        uiPrefs = m_uiPrefs;
        iterations = m_activeIterations;
        path = vaultFilePath();
        generation = m_vaultGeneration;
        m_dirty = false;
    }

    QByteArray bytes;
    QString err;
    const bool encrypted = JweVault::encrypt(document, passphrase, uiPrefs, iterations, bytes, &err);
    const bool written = encrypted && writeFileAtomically(path, bytes, &err);
    if (!written) {
        QMutexLocker locker(&m_stateMutex);
        if (m_vaultGeneration == generation && m_store.isOpen()) {
            m_dirty = true;
        }
        if (errorOut != nullptr) {
            *errorOut = err;
        }
        return false;
    }
    return true;
}

VaultResult VaultService::createVault(const SecureByteBuffer& passphrase,
                                      const QString& initialDisplayName,
                                      int pbkdf2Iterations)
{
    lockVault();

    if (CryptoUtils::utf8CodePointCount(passphrase)
        < CryptoUtils::kMinPassphraseCharacters) {
        return {VaultStatus::WeakPassphrase,
                QStringLiteral("Master passphrase must be at least 10 characters."), 0};
    }
    if (pbkdf2Iterations < JweVault::kMinIterations
        || pbkdf2Iterations > JweVault::kMaxIterations) {
        return {VaultStatus::InvalidMetadata,
                QStringLiteral("PBKDF2 iteration count is outside the accepted security range."), 0};
    }

    const QJsonObject document = VaultStore::createEmptyDocument(initialDisplayName);
    const VaultUiPrefs uiPrefs = readUiPrefs();
    QByteArray bytes;
    QString err;
    if (!JweVault::encrypt(document, passphrase, uiPrefs, pbkdf2Iterations, bytes, &err)) {
        return {VaultStatus::StorageError, err, 0};
    }
    const QString path = vaultFilePath();
    if (!writeFileAtomically(path, bytes, &err)) {
        return {VaultStatus::IoError, err, 0};
    }

    {
        QMutexLocker locker(&m_stateMutex);
        m_store.open(document);
        m_activePassphrase = passphrase;
        m_activeIterations = pbkdf2Iterations;
        m_uiPrefs = uiPrefs;
        m_dirty = false;
        m_consecutiveFailures = 0;
        m_backoffUntilUtcMs = 0;
        ++m_vaultGeneration;
    }
    emit vaultUnlocked();
    return {VaultStatus::Ok, QString(), 0};
}

int VaultService::consecutiveFailures() const noexcept
{
    QMutexLocker locker(&m_stateMutex);
    return m_consecutiveFailures;
}

int VaultService::remainingBackoffSeconds() const noexcept
{
    QMutexLocker locker(&m_stateMutex);
    const qint64 now = currentUtcMs();
    if (m_backoffUntilUtcMs <= now) {
        return 0;
    }
    return static_cast<int>((m_backoffUntilUtcMs - now + 999) / 1000);
}

VaultResult VaultService::unlockVault(const SecureByteBuffer& passphrase)
{
    const int waitSec = remainingBackoffSeconds();
    if (waitSec > 0) {
        return {VaultStatus::BackoffActive,
                QStringLiteral("Too many failed attempts. Please wait %1 seconds.").arg(waitSec),
                waitSec};
    }

    lockVault();

    const QString path = vaultFilePath();
    if (!QFileInfo::exists(path)) {
        return {VaultStatus::IoError, QStringLiteral("Encrypted vault file is missing."), 0};
    }

    QByteArray bytes;
    QString err;
    if (!readFileBounded(path, bytes, &err)) {
        return {VaultStatus::IoError, err, 0};
    }

    JweDecryptResult decrypted = JweVault::decrypt(bytes, passphrase);
    if (decrypted.status == JweStatus::IncorrectPassphrase) {
        QMutexLocker locker(&m_stateMutex);
        ++m_consecutiveFailures;
        const int delaySec = clampBackoffDelay(m_consecutiveFailures);
        if (delaySec > 0) {
            m_backoffUntilUtcMs = currentUtcMs() + static_cast<qint64>(delaySec) * 1000LL;
        }
        return {VaultStatus::IncorrectPassphrase, QStringLiteral("Incorrect passphrase"), delaySec};
    }
    if (!decrypted.ok()) {
        return {statusFromJwe(decrypted.status), decrypted.errorMessage, 0};
    }

    QJsonObject document = decrypted.payload;
    bool migrated = false;
    if (!VaultStore::normalizeDocument(document, &migrated, &err)) {
        return {VaultStatus::InvalidMetadata, err, 0};
    }
    if (migrated) {
        QByteArray upgraded;
        if (!JweVault::encrypt(document, passphrase, decrypted.uiPrefs,
                               decrypted.pbkdf2Iterations, upgraded, &err)
            || !writeFileAtomically(path, upgraded, &err)) {
            return {VaultStatus::StorageError, err, 0};
        }
    }

    {
        QMutexLocker locker(&m_stateMutex);
        m_store.open(document);
        m_activePassphrase = passphrase;
        m_activeIterations = decrypted.pbkdf2Iterations;
        m_uiPrefs = decrypted.uiPrefs;
        m_dirty = false;
        m_consecutiveFailures = 0;
        m_backoffUntilUtcMs = 0;
        ++m_vaultGeneration;
    }
    emit vaultUnlocked();
    return {VaultStatus::Ok, QString(), 0};
}

bool VaultService::verifyCurrentPassphrase(const SecureByteBuffer& passphrase) const
{
    QMutexLocker locker(&m_stateMutex);
    if (!m_store.isOpen() || m_activePassphrase.empty()) {
        return false;
    }
    return CryptoUtils::constantTimeEquals(passphrase, m_activePassphrase);
}

VaultResult VaultService::changePassphrase(const SecureByteBuffer& currentPassphrase,
                                           const SecureByteBuffer& newPassphrase,
                                           int pbkdf2Iterations)
{
    if (!isUnlocked()) {
        return {VaultStatus::StorageError, QStringLiteral("Vault is currently locked."), 0};
    }
    if (!verifyCurrentPassphrase(currentPassphrase)) {
        return {VaultStatus::IncorrectPassphrase, QStringLiteral("Incorrect passphrase"), 0};
    }
    if (CryptoUtils::utf8CodePointCount(newPassphrase) < CryptoUtils::kMinPassphraseCharacters) {
        return {VaultStatus::WeakPassphrase,
                QStringLiteral("New passphrase must be at least 10 characters."), 0};
    }
    if (pbkdf2Iterations < JweVault::kMinIterations
        || pbkdf2Iterations > JweVault::kMaxIterations) {
        return {VaultStatus::InvalidMetadata,
                QStringLiteral("PBKDF2 iteration count is outside the accepted security range."), 0};
    }

    QString err;
    if (!flushPendingSave(&err)) {
        return {VaultStatus::StorageError, err, 0};
    }

    QJsonObject document;
    VaultUiPrefs uiPrefs;
    QString path;
    quint64 generation = 0;
    {
        QMutexLocker locker(&m_stateMutex);
        if (!m_store.isOpen()) {
            return {VaultStatus::StorageError, QStringLiteral("Vault is currently locked."), 0};
        }
        document = m_store.document();
        uiPrefs = m_uiPrefs;
        path = vaultFilePath();
        generation = m_vaultGeneration;
    }

    QByteArray bytes;
    if (!JweVault::encrypt(document, newPassphrase, uiPrefs, pbkdf2Iterations, bytes, &err)) {
        return {VaultStatus::StorageError, err, 0};
    }
    if (!writeFileAtomically(path, bytes, &err)) {
        return {VaultStatus::IoError, err, 0};
    }

    {
        QMutexLocker locker(&m_stateMutex);
        if (m_vaultGeneration != generation || !m_store.isOpen()) {
            return {VaultStatus::StorageError,
                    QStringLiteral("Vault was locked while the passphrase change was being saved."), 0};
        }
        m_activePassphrase = newPassphrase;
        m_activeIterations = pbkdf2Iterations;
        m_dirty = false;
    }
    return {VaultStatus::Ok, QString(), 0};
}

VaultResult VaultService::exportBackup(const QString& destFilePath)
{
    if (!isUnlocked()) {
        return {VaultStatus::StorageError,
                QStringLiteral("Vault must be unlocked before exporting a backup."), 0};
    }
    QString err;
    if (!flushPendingSave(&err)) {
        return {VaultStatus::StorageError, err, 0};
    }
    if (destFilePath.trimmed().isEmpty()) {
        return {VaultStatus::IoError, QStringLiteral("Choose a destination file for the backup."), 0};
    }

    const QString source = vaultFilePath();
    const QString dest = QDir::cleanPath(QFileInfo(destFilePath.trimmed()).absoluteFilePath());
    if (dest.compare(source, Qt::CaseInsensitive) == 0) {
        return {VaultStatus::IoError,
                QStringLiteral("Choose a different file name for the backup copy."), 0};
    }

    QByteArray bytes;
    if (!readFileBounded(source, bytes, &err)) {
        return {VaultStatus::IoError, err, 0};
    }
    if (!writeFileAtomically(dest, bytes, &err)) {
        return {VaultStatus::IoError, err, 0};
    }
    return {VaultStatus::Ok, QString(), 0};
}

VaultResult VaultService::importBackup(const QString& sourceFilePath,
                                       const SecureByteBuffer& backupPassphrase)
{
    if (!isUnlocked()) {
        return {VaultStatus::StorageError,
                QStringLiteral("Vault must be unlocked before importing a backup."), 0};
    }
    QString err;
    if (!flushPendingSave(&err)) {
        return {VaultStatus::StorageError, err, 0};
    }

    QByteArray sourceBytes;
    if (!readFileBounded(sourceFilePath.trimmed(), sourceBytes, &err)) {
        return {VaultStatus::IoError, err, 0};
    }
    JweDecryptResult decrypted = JweVault::decrypt(sourceBytes, backupPassphrase);
    if (!decrypted.ok()) {
        const QString message = decrypted.status == JweStatus::IncorrectPassphrase
                                    ? QStringLiteral("Incorrect backup passphrase or corrupted backup.")
                                    : decrypted.errorMessage;
        return {statusFromJwe(decrypted.status), message, 0};
    }

    QJsonObject document = decrypted.payload;
    bool migrated = false;
    if (!VaultStore::normalizeDocument(document, &migrated, &err)) {
        return {VaultStatus::InvalidMetadata, err, 0};
    }

    QByteArray bytesToWrite = sourceBytes;
    if (migrated) {
        if (!JweVault::encrypt(document, backupPassphrase, decrypted.uiPrefs,
                               decrypted.pbkdf2Iterations, bytesToWrite, &err)) {
            return {VaultStatus::StorageError, err, 0};
        }
    }
    const QString livePath = vaultFilePath();
    quint64 generation = 0;
    {
        QMutexLocker locker(&m_stateMutex);
        if (!m_store.isOpen()) {
            return {VaultStatus::StorageError,
                    QStringLiteral("Vault is currently locked."), 0};
        }
        generation = m_vaultGeneration;
    }
    if (!writeFileAtomically(livePath, bytesToWrite, &err)) {
        return {VaultStatus::IoError, err, 0};
    }

    {
        QMutexLocker locker(&m_stateMutex);
        if (m_vaultGeneration != generation || !m_store.isOpen()) {
            return {VaultStatus::StorageError,
                    QStringLiteral("Vault was locked while the backup was being imported."), 0};
        }
        m_store.open(document);
        m_activePassphrase = backupPassphrase;
        m_activeIterations = decrypted.pbkdf2Iterations;
        m_uiPrefs = decrypted.uiPrefs;
        m_dirty = false;
        ++m_vaultGeneration;
    }
    return {VaultStatus::Ok, QString(), 0};
}

VaultResult VaultService::importBackupToVaultFile(const QString& sourceFilePath,
                                                  const SecureByteBuffer& backupPassphrase,
                                                  const QString& destVaultFilePath)
{
    QString err;
    QByteArray sourceBytes;
    if (!readFileBounded(sourceFilePath.trimmed(), sourceBytes, &err)) {
        return {VaultStatus::IoError, err, 0};
    }
    JweDecryptResult decrypted = JweVault::decrypt(sourceBytes, backupPassphrase);
    if (!decrypted.ok()) {
        const QString message = decrypted.status == JweStatus::IncorrectPassphrase
                                    ? QStringLiteral("Incorrect backup passphrase or corrupted backup.")
                                    : decrypted.errorMessage;
        return {statusFromJwe(decrypted.status), message, 0};
    }

    QJsonObject document = decrypted.payload;
    bool migrated = false;
    if (!VaultStore::normalizeDocument(document, &migrated, &err)) {
        return {VaultStatus::InvalidMetadata, err, 0};
    }

    QByteArray bytesToWrite = sourceBytes;
    if (migrated) {
        if (!JweVault::encrypt(document, backupPassphrase, decrypted.uiPrefs,
                               decrypted.pbkdf2Iterations, bytesToWrite, &err)) {
            return {VaultStatus::StorageError, err, 0};
        }
    }

    const QString defaultPath = QDir::cleanPath(QDir(m_dataDir).filePath(defaultVaultFileName()));
    const QString target = destVaultFilePath.trimmed().isEmpty()
                               ? defaultPath
                               : QDir::cleanPath(QFileInfo(destVaultFilePath.trimmed()).absoluteFilePath());

    // Close any current vault before writing the restored file so a pending
    // debounced save can never overwrite the restored bytes (including when
    // the target happens to be the previously active path).
    lockVault();
    if (!writeFileAtomically(target, bytesToWrite, &err)) {
        return {VaultStatus::IoError, err, 0};
    }
    {
        QMutexLocker locker(&m_stateMutex);
        if (target.compare(defaultPath, Qt::CaseInsensitive) == 0) {
            m_customVaultPath.clear();
        } else {
            m_customVaultPath = target;
        }
        m_store.open(document);
        m_activePassphrase = backupPassphrase;
        m_activeIterations = decrypted.pbkdf2Iterations;
        m_uiPrefs = decrypted.uiPrefs;
        m_dirty = false;
        m_consecutiveFailures = 0;
        m_backoffUntilUtcMs = 0;
        ++m_vaultGeneration;
    }
    recordRecentVault(target);
    emit vaultUnlocked();
    return {VaultStatus::Ok, QString(), 0};
}

void VaultService::clearActiveState()
{
    QMutexLocker locker(&m_stateMutex);
    m_store.close();
    m_activePassphrase.clear();
    m_activeIterations = JweVault::kDefaultIterations;
    m_uiPrefs = {};
    m_dirty = false;
    ++m_vaultGeneration;
}

void VaultService::lockVault() noexcept
{
    bool wasOpen = false;
    try {
        (void)flushPendingSave(nullptr);
        {
            QMutexLocker locker(&m_stateMutex);
            wasOpen = m_store.isOpen() || !m_activePassphrase.empty();
            clearActiveState();
        }
    } catch (...) {
        QMutexLocker locker(&m_stateMutex);
        wasOpen = m_store.isOpen() || !m_activePassphrase.empty();
        clearActiveState();
    }
    if (wasOpen) {
        emit vaultLocked();
    }
}

void VaultService::bestEffortOverwriteAndRemove(const QString& path)
{
    if (!QFileInfo::exists(path)) {
        return;
    }
    QFile file(path);
    if (file.open(QIODevice::ReadWrite)) {
        const qint64 sz = file.size();
        file.seek(0);
        QByteArray randBuf(32768, Qt::Uninitialized);
        qint64 remaining = sz;
        while (remaining > 0) {
            const qint64 chunk = std::min<qint64>(remaining, randBuf.size());
            CryptoUtils::fillRandomBytes(reinterpret_cast<uint8_t*>(randBuf.data()),
                                         static_cast<std::size_t>(chunk));
            if (file.write(randBuf.constData(), chunk) <= 0) {
                break;
            }
            remaining -= chunk;
        }
        file.flush();
        file.close();
        scrubMemory(randBuf.data(), static_cast<std::size_t>(randBuf.size()));
    }
    QFile::remove(path);
}

VaultResult VaultService::secureWipe(const SecureByteBuffer& currentPassphrase, const QString& confirmationWord)
{
    if (confirmationWord != QStringLiteral("DELETE")) {
        return {VaultStatus::InvalidMetadata,
                QStringLiteral("Type DELETE in uppercase to confirm secure wipe."), 0};
    }
    if (!verifyCurrentPassphrase(currentPassphrase)) {
        return {VaultStatus::IncorrectPassphrase, QStringLiteral("Incorrect passphrase"), 0};
    }

    lockVault();

    const QString vaultBase = vaultFilePath();
    const QStringList fixedTargets = {
        vaultBase,
        vaultBase + QStringLiteral(".tmp"),
        vaultBase + QStringLiteral(".bak"),
    };
    for (const QString& target : fixedTargets) {
        bestEffortOverwriteAndRemove(target);
    }

    // Also remove leftover sidecars from older app versions in the app data
    // directory so a wipe leaves no legacy plaintext metadata or DB behind.
    QDir dir(m_dataDir);
    const QFileInfoList leftovers = dir.entryInfoList(
        {QStringLiteral("*.tmp"), QStringLiteral("*.bak"),
         QStringLiteral("vault.meta*"), QStringLiteral("moodboost.db*")},
        QDir::Files | QDir::Hidden);
    for (const QFileInfo& info : leftovers) {
        bestEffortOverwriteAndRemove(info.absoluteFilePath());
    }

    {
        QMutexLocker locker(&m_stateMutex);
        m_consecutiveFailures = 0;
        m_backoffUntilUtcMs = 0;
    }
    emit vaultWiped();
    return {VaultStatus::Ok, QString(), 0};
}

} // namespace moodboost

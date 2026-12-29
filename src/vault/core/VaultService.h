// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/CryptoUtils.h"
#include "core/JweVault.h"
#include "core/SecureBuffer.h"
#include "core/Types.h"
#include "core/VaultStore.h"

#include <QFutureWatcher>
#include <QMutex>
#include <QObject>
#include <QRecursiveMutex>
#include <QString>
#include <QStringList>
#include <QTimer>

namespace moodboost {

enum class VaultStatus {
    Ok,
    IncorrectPassphrase,
    BackoffActive,
    InvalidMetadata,
    WeakPassphrase,
    IntegrityFailure,
    StorageError,
    IoError
};

struct VaultResult {
    VaultStatus status = VaultStatus::Ok;
    QString errorMessage;
    int retryAfterSeconds = 0;

    bool ok() const noexcept { return status == VaultStatus::Ok; }
};

/// Owns the single-file JWE vault (`moodboost.jwe`), the in-memory JSON
/// document store, encrypted persistence, backups, and lock lifecycle.
class VaultService : public QObject {
    Q_OBJECT

public:
    explicit VaultService(const QString& dataDir = QString(), QObject* parent = nullptr);
    ~VaultService() override;

    QString dataDirectory() const { return m_dataDir; }
    QString vaultFilePath() const;

    /// Switches the active vault target to a user-chosen `.jwe` file
    /// (or restores `<dataDir>/moodboost.jwe` when empty).
    void setVaultFilePath(const QString& jweFilePath);
    void resetToDefaultVault();

    /// Non-sensitive list of recently opened vault paths.
    QStringList recentVaultPaths() const;
    void recordRecentVault(const QString& jweFilePath) const;

    bool vaultExists() const;
    bool isUnlocked() const noexcept;

    /// UI preferences are stored in the JWE protected header (authenticated,
    /// readable before unlock so the lock screen can match the theme).
    VaultUiPrefs readUiPrefs() const;
    bool updateUiPrefs(const VaultUiPrefs& prefs, QString* errorOut = nullptr);

    /// Creates `<vault>.jwe` containing an empty versioned JSON document.
    VaultResult createVault(const SecureByteBuffer& passphrase,
                            const QString& initialDisplayName = QString(),
                            int pbkdf2Iterations = JweVault::kDefaultIterations);

    /// Unlocks the current `.jwe` vault file with exponential backoff after failures.
    VaultResult unlockVault(const SecureByteBuffer& passphrase);

    /// Verifies `passphrase` against the active in-memory passphrase in constant time.
    bool verifyCurrentPassphrase(const SecureByteBuffer& passphrase) const;

    /// Re-encrypts the whole vault with a fresh salt/nonce under `newPassphrase`.
    VaultResult changePassphrase(const SecureByteBuffer& currentPassphrase,
                                 const SecureByteBuffer& newPassphrase,
                                 int pbkdf2Iterations = JweVault::kDefaultIterations);

    /// Exports an exact encrypted copy of the live `.jwe` vault (same passphrase).
    VaultResult exportBackup(const QString& destFilePath);

    /// Imports a `.jwe` backup over the currently unlocked vault. The backup's
    /// passphrase becomes the active vault passphrase.
    VaultResult importBackup(const QString& sourceFilePath,
                             const SecureByteBuffer& backupPassphrase);

    /// Restores a `.jwe` backup to a target vault path (usable while locked).
    VaultResult importBackupToVaultFile(const QString& sourceFilePath,
                                        const SecureByteBuffer& backupPassphrase,
                                        const QString& destVaultFilePath);

    /// Flushes pending debounced changes, closes the store, and scrubs secrets.
    void lockVault() noexcept;

    /// Synchronously saves pending changes now (used before backups/lock/quit).
    bool flushPendingSave(QString* errorOut = nullptr);

    /// Best-effort random overwrite + deletion of the vault and leftover temp files.
    VaultResult secureWipe(const SecureByteBuffer& currentPassphrase, const QString& confirmationWord);

    int consecutiveFailures() const noexcept;
    int remainingBackoffSeconds() const noexcept;

    VaultStore& store() { return m_store; }
    const VaultStore& store() const { return m_store; }

signals:
    void vaultUnlocked();
    void vaultLocked();
    void vaultWiped();
    void uiPrefsChanged(const moodboost::VaultUiPrefs& prefs);

private:
    void onStoreChanged();
    void scheduleSaveTimer();
    void onAsyncSaveFinished();
    void clearActiveState();
    static bool readFileBounded(const QString& path, QByteArray& out, QString* errorOut);
    static bool writeFileAtomically(const QString& path, const QByteArray& bytes, QString* errorOut);
    static void bestEffortOverwriteAndRemove(const QString& path);

    QString m_dataDir;
    QString m_customVaultPath;
    VaultStore m_store;

    mutable QRecursiveMutex m_stateMutex;
    QMutex m_saveMutex;
    SecureByteBuffer m_activePassphrase;
    int m_activeIterations = JweVault::kDefaultIterations;
    VaultUiPrefs m_uiPrefs;
    quint64 m_vaultGeneration = 0;
    bool m_dirty = false;
    int m_consecutiveFailures = 0;
    qint64 m_backoffUntilUtcMs = 0;

    QTimer m_saveTimer;
    QFutureWatcher<void> m_saveWatcher;
    bool m_asyncSaveRunning = false;
    bool m_asyncSavePending = false;
};

} // namespace moodboost

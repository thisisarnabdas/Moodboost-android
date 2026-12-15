// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <cstdint>

class Database;

// Desktop-compatible encrypted vault (mirrors src/core/VaultService):
//  - vault.meta JSON (format 2): Argon2id params (main + optional
//    pending for crash-safe rekey) + UI prefs, stored in plaintext
//    beside the database so the unlock screen can read theme prefs.
//  - moodboost.db: SQLCipher database keyed with the raw 32-byte
//    Argon2id output (PRAGMA key = "x'<64 hex>'").
//  - .mbbackup files: [MBBK][u16 BE = 1][u32 BE headerLen][KDF JSON]
//    [SQLCipher DB encrypted under the backup passphrase key].
// Vault files are therefore directly interchangeable with the desktop
// app when the same passphrase is used on both devices.
class Vault {
public:
    struct KdfParams {
        QString kdf = QStringLiteral("argon2id");
        uint32_t mKib = 131072;
        uint32_t t = 3;
        uint32_t p = 1;
        QByteArray salt; // 16 bytes
    };

    struct UiPrefs {
        QString theme = QStringLiteral("system"); // "light" | "dark" | "system"
        QString language = QStringLiteral("en");
        int textScale = 100;
    };

    Vault();

    QString dataDirectory() const { return m_dataDir; }
    QString databasePath() const;
    QString metaPath() const;
    bool vaultExists() const;
    bool isUnlocked() const { return !m_activeKey.isEmpty(); }
    const QByteArray &activeKey() const { return m_activeKey; }
    const KdfParams &activeKdf() const { return m_activeKdf; }
    int remainingBackoffSeconds() const;

    UiPrefs readUiPrefs() const;
    bool saveUiPrefs(const UiPrefs &prefs, QString *errorOut = nullptr);

    // Creates a fresh vault DB + meta at databasePath(), opening `db`
    // in place and leaving it open (desktop VaultService::createVault
    // uses m_database.openEncrypted the same way). On success outKey
    // holds the derived key; Vault keeps its own copy for rekey/backup.
    bool createVault(Database &db, const QString &passphrase, const QString &displayName,
                     QByteArray &outKey, QString *errorOut = nullptr);

    // Verifies passphrase (with backoff + pending-KDF crash recovery),
    // opening `db` in place on success (desktop unlockVault parity).
    bool unlock(Database &db, const QString &passphrase, QByteArray &outKey, QString *errorOut = nullptr);

    void lock(); // scrubs the active key (Database must already be closed)

    bool verifyPassphrase(const QString &passphrase) const;
    // Two-phase passphrase change (derive off-thread, rekey on GUI thread):
    bool prepareNewKey(const QString &currentPassphrase, const QString &newPassphrase,
                       KdfParams &outParams, QByteArray &outKey, QString *errorOut = nullptr);
    bool applyNewKey(Database &db, const KdfParams &nextKdf, const QByteArray &nextKey,
                     QString *errorOut = nullptr);

    // .mbbackup export (needs unlocked Database handle) / import while
    // unlocked (rekeys backup payload to the active key, swaps files via
    // AppController-managed close/reopen) / import to a fresh vault file
    // while locked (installs DB + meta, unlocks with the backup key).
    bool exportBackup(Database &db, const QString &destPath,
                      const QString &backupPassphrase, QString *errorOut = nullptr);
    // Two-phase import while unlocked: prepare (off-thread staging crypto)
    // then apply (GUI-thread file swap + reopen).
    bool prepareImportRekeyed(const QString &sourcePath, const QString &backupPassphrase,
                              QString &outTmpRekeyed, QString *errorOut = nullptr);
    bool applyImportedDb(Database &db, const QString &tmpRekeyed, QString *errorOut = nullptr);
    bool importBackupToVaultFile(Database &db, const QString &sourcePath, const QString &backupPassphrase,
                                 QByteArray &outKey, QString *errorOut = nullptr);

    QStringList recentVaultPaths() const;
    void recordRecentVault(const QString &dbFilePath) const;
    void ensureSyncIgnoreFile() const;
    void removeStaleSidecars() const;

    // KDF helpers (Botan Argon2id), desktop KeyDerivation parity.
    static KdfParams createDefaultParams();
    static bool validateParams(const KdfParams &params, QString *errorOut = nullptr);
    static QByteArray deriveKey(const QString &passphrase, const KdfParams &params);
    static QByteArray generateSalt(int bytes = 16);
    static int evaluatePassphraseStrength(const QString &passphrase, QString *feedbackOut = nullptr);

private:
    struct Meta {
        int format = 2;
        KdfParams main;
        bool hasPending = false;
        KdfParams pending;
        UiPrefs ui;
    };

    bool loadMeta(Meta &out, QString *errorOut) const;
    bool saveMeta(const Meta &meta, QString *errorOut = nullptr) const;
    QByteArray serializeMeta(const Meta &meta) const;
    bool parseMeta(const QByteArray &raw, Meta &out, QString *errorOut) const;
    static void scrub(QByteArray &buf);

    QString m_dataDir;
    QByteArray m_activeKey;
    KdfParams m_activeKdf;
    int m_consecutiveFailures = 0;
    qint64 m_backoffUntilUtcMs = 0;
};

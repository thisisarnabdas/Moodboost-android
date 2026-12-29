// SPDX-License-Identifier: GPL-3.0-or-later
// Android JWE interop tests (Slice A). Adapted from desktop
// tests/tst_security.cpp (same 8 slots, verbatim bodies) plus
// testGoldenFixtureDecrypts() against fixtures/golden-vault.jwe and
// envelope member-length assertions in testJweBackendAndPolicy().
// Host-runnable: needs Qt6::Test + mb_vault + mb_data (see
// findings-A-inventory.md for the exact CMake wiring Slice C owns).
#include <QtTest>

#include "core/CryptoUtils.h"
#include "core/JweVault.h"
#include "core/SecureBuffer.h"
#include "core/Types.h"
#include "core/VaultService.h"
#include "core/VaultStore.h"
#include "repositories/MoodRepository.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <memory>

using namespace moodboost;

namespace {

SecureByteBuffer makeSecret(const char* utf8) {
    QString s = QString::fromUtf8(utf8);
    return secureFromQStringAndClear(s);
}

QByteArray readAll(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    return f.readAll();
}

bool writeAll(const QString& path, const QByteArray& bytes) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    return f.write(bytes) == bytes.size();
}

QJsonObject decodeProtectedHeader(const QJsonObject& envelope) {
    const auto decoded = QByteArray::fromBase64Encoding(
        envelope.value(QStringLiteral("protected")).toString().toLatin1(),
        QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded) {
        return {};
    }
    return QJsonDocument::fromJson(*decoded).object();
}

QJsonObject makeTestPayload() {
    QJsonObject settings;
    settings.insert(QStringLiteral("display_name"), QStringLiteral("Tester"));
    QJsonObject doc;
    doc.insert(QStringLiteral("schemaVersion"), 1);
    doc.insert(QStringLiteral("settings"), settings);
    doc.insert(QStringLiteral("moods"), QJsonArray());
    return doc;
}

} // namespace

class TestJweInterop : public QObject {
    Q_OBJECT

private slots:
    void testJweBackendAndPolicy();
    void testVaultCreateUnlockEncryptionAndWrongPassphrase();
    void testPassphraseChangeReencryptsWholeFile();
    void testBackupExportImportRoundTripAndTamperRejection();
    void testRestoreBackupToNewVaultFile();
    void testUiPrefsLiveInAuthenticatedProtectedHeader();
    void testMalformedAndLegacyFilesAreRejected();
    void testPayloadSchemaHasNoAiChatCollections();
    void testGoldenFixtureDecrypts();
};

void TestJweInterop::testJweBackendAndPolicy() {
    QString version;
    QVERIFY(JweVault::verifyBackend(&version));
    QVERIFY(version.contains(QStringLiteral("cjose")));
    QVERIFY(version.contains(QStringLiteral("OpenSSL")));

    const SecureByteBuffer pass = makeSecret(QStringLiteral("CorrectHorseBattery99!").toUtf8().constData());
    const QJsonObject payload = makeTestPayload();
    VaultUiPrefs ui;
    ui.theme = QStringLiteral("dark");
    ui.language = QStringLiteral("bn");
    ui.textScale = 130;

    QByteArray first;
    QString err;
    QVERIFY2(JweVault::encrypt(payload, pass, ui, JweVault::kMinIterations, first, &err),
             qPrintable(err));
    QByteArray second;
    QVERIFY2(JweVault::encrypt(payload, pass, ui, JweVault::kMinIterations, second, &err),
             qPrintable(err));
    QVERIFY(first != second);
    QVERIFY(!first.contains("CorrectHorseBattery99"));
    QVERIFY(!first.contains("display_name"));
    QVERIFY(!first.contains("Tester"));

    const QJsonObject envelope = QJsonDocument::fromJson(first).object();
    for (const QString& key : {QStringLiteral("protected"), QStringLiteral("iv"),
                               QStringLiteral("ciphertext"), QStringLiteral("tag"),
                               QStringLiteral("encrypted_key")}) {
        QVERIFY2(envelope.contains(key), qPrintable(key));
        QVERIFY(!envelope.value(key).toString().isEmpty());
    }
    const QJsonObject envelope2 = QJsonDocument::fromJson(second).object();
    QVERIFY(envelope.value(QStringLiteral("iv")) != envelope2.value(QStringLiteral("iv")));
    QVERIFY(envelope.value(QStringLiteral("protected")) != envelope2.value(QStringLiteral("protected")));
    QVERIFY(envelope.value(QStringLiteral("ciphertext")) != envelope2.value(QStringLiteral("ciphertext")));

    const QJsonObject header = decodeProtectedHeader(envelope);
    QCOMPARE(header.value(QStringLiteral("alg")).toString(), QStringLiteral("PBES2-HS512+A256KW"));
    QCOMPARE(header.value(QStringLiteral("enc")).toString(), QStringLiteral("A256GCM"));
    QCOMPARE(header.value(QStringLiteral("p2c")).toInt(), JweVault::kMinIterations);
    QVERIFY(!header.value(QStringLiteral("p2s")).toString().isEmpty());
    const QJsonObject uiObj = header.value(QStringLiteral("ui")).toObject();
    QCOMPARE(uiObj.value(QStringLiteral("theme")).toString(), QStringLiteral("dark"));
    QCOMPARE(uiObj.value(QStringLiteral("language")).toString(), QStringLiteral("bn"));
    QCOMPARE(uiObj.value(QStringLiteral("textScale")).toInt(), 130);

    // Format constants (desktop cjose): p2s = 16 random bytes, iv = 12,
    // tag = 16, encrypted_key = wrapped 32-byte CEK + 8-byte KW overhead.
    const auto b64uLen = [](const QString& text) {
        const auto decoded = QByteArray::fromBase64Encoding(
            text.toLatin1(),
            QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
        return decoded ? (*decoded).size() : qsizetype(-1);
    };
    QCOMPARE(b64uLen(header.value(QStringLiteral("p2s")).toString()), qsizetype(16));
    QCOMPARE(b64uLen(envelope.value(QStringLiteral("iv")).toString()), qsizetype(12));
    QCOMPARE(b64uLen(envelope.value(QStringLiteral("tag")).toString()), qsizetype(16));
    QCOMPARE(b64uLen(envelope.value(QStringLiteral("encrypted_key")).toString()), qsizetype(40));
    QVERIFY(!envelope.contains(QStringLiteral("recipients")));
    QVERIFY(!envelope.contains(QStringLiteral("unprotected")));
    QVERIFY(!header.contains(QStringLiteral("zip")));

    const JweDecryptResult decrypted = JweVault::decrypt(first, pass);
    QVERIFY2(decrypted.ok(), qPrintable(decrypted.errorMessage));
    QCOMPARE(decrypted.payload.value(QStringLiteral("schemaVersion")).toInt(), 1);
    QCOMPARE(decrypted.payload.value(QStringLiteral("settings")).toObject()
                 .value(QStringLiteral("display_name")).toString(),
             QStringLiteral("Tester"));
    QCOMPARE(decrypted.pbkdf2Iterations, JweVault::kMinIterations);
    QCOMPARE(decrypted.uiPrefs.theme, QStringLiteral("dark"));
    QCOMPARE(decrypted.uiPrefs.textScale, 130);

    const SecureByteBuffer wrong = makeSecret(QStringLiteral("WrongPassphrase123!").toUtf8().constData());
    QCOMPARE(JweVault::decrypt(first, wrong).status, JweStatus::IncorrectPassphrase);

    // Any modified ciphertext/tag byte must fail authentication.
    QByteArray tamperedCipher = first;
    const QJsonObject envCopy = envelope;
    Q_UNUSED(envCopy);
    const int cipherIdx = tamperedCipher.indexOf("\"ciphertext\":\"");
    QVERIFY(cipherIdx >= 0);
    const int valuePos = cipherIdx + 14;
    const char original = tamperedCipher.at(valuePos);
    tamperedCipher[valuePos] = (original == 'A') ? 'B' : 'A';
    QVERIFY(!JweVault::decrypt(tamperedCipher, pass).ok());

    // Policy: encryption below the floor is refused.
    QByteArray weak;
    QVERIFY(!JweVault::encrypt(payload, pass, ui, JweVault::kMinIterations - 1, weak, &err));

    // Policy: a crafted header downgrading p2c below the floor is rejected
    // before cjose runs PBKDF2.
    QJsonObject downgraded = envelope;
    QJsonObject downgradedHeader = header;
    downgradedHeader.insert(QStringLiteral("p2c"), 1000);
    downgraded.insert(QStringLiteral("protected"),
                      QString::fromLatin1(QJsonDocument(downgradedHeader).toJson(QJsonDocument::Compact).toBase64(
                          QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)));
    const QByteArray downgradedBytes = QJsonDocument(downgraded).toJson(QJsonDocument::Compact);
    const JweDecryptResult downgradedRes = JweVault::decrypt(downgradedBytes, pass);
    QCOMPARE(downgradedRes.status, JweStatus::InvalidMetadata);
    QVERIFY(!downgradedRes.ok());
}

void TestJweInterop::testVaultCreateUnlockEncryptionAndWrongPassphrase() {
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    VaultService vault(tmpDir.path());
    const VaultResult createRes = vault.createVault(
        makeSecret("CorrectHorseBattery99!"),
        QStringLiteral("SecurityUser"),
        JweVault::kMinIterations);
    QVERIFY2(createRes.ok(), qPrintable(createRes.errorMessage));
    QVERIFY(vault.isUnlocked());
    QVERIFY(vault.vaultExists());
    QVERIFY(vault.vaultFilePath().endsWith(QStringLiteral("moodboost.jwe")));

    const QByteArray raw = readAll(vault.vaultFilePath());
    QVERIFY(!raw.isEmpty());
    QVERIFY(!raw.startsWith("SQLite format 3"));
    const QJsonObject env = QJsonDocument::fromJson(raw).object();
    QVERIFY(env.contains(QStringLiteral("ciphertext")));
    QVERIFY(!raw.contains("SecurityUser"));

    qint64 insertedId = 0;
    {
        MoodRepository moodRepo(vault.store());
        MoodEntry entry;
        entry.moodKey = QStringLiteral("happy");
        entry.valence = 2;
        entry.note = QStringLiteral("Vault encryption round-trip check");
        entry.createdAt = 1773000000000LL;
        entry.tzOffsetMin = 60;
        insertedId = moodRepo.insert(entry);
        QVERIFY(insertedId > 0);
    }

    vault.lockVault();
    QVERIFY(!vault.isUnlocked());

    const VaultResult wrongRes = vault.unlockVault(makeSecret("WrongPassphrase123!"));
    QCOMPARE(wrongRes.status, VaultStatus::IncorrectPassphrase);
    QVERIFY(!vault.isUnlocked());

    const VaultResult unlockRes = vault.unlockVault(makeSecret("CorrectHorseBattery99!"));
    QVERIFY2(unlockRes.ok(), qPrintable(unlockRes.errorMessage));
    QVERIFY(vault.isUnlocked());

    MoodRepository moodRepoAfter(vault.store());
    const auto loaded = moodRepoAfter.findById(insertedId);
    QVERIFY(loaded.has_value());
    QCOMPARE(loaded->moodKey, QStringLiteral("happy"));
    QCOMPARE(loaded->valence, 2);
    QCOMPARE(loaded->note, QStringLiteral("Vault encryption round-trip check"));
}

void TestJweInterop::testPassphraseChangeReencryptsWholeFile() {
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    const char* oldPass = "OldStrongPassphrase99!";
    const char* newPass = "NewStrongPassphrase99!";
    qint64 entryId = 0;

    VaultService vault(tmpDir.path());
    QVERIFY(vault.createVault(makeSecret(oldPass), QStringLiteral("ChangeUser"),
                              JweVault::kMinIterations).ok());
    {
        MoodRepository moodRepo(vault.store());
        MoodEntry entry;
        entry.moodKey = QStringLiteral("calm");
        entry.valence = 1;
        entry.note = QStringLiteral("Persisted across re-encryption");
        entry.createdAt = 1773000100000LL;
        entry.tzOffsetMin = -300;
        entryId = moodRepo.insert(entry);
        QVERIFY(entryId > 0);
    }
    const QByteArray before = readAll(vault.vaultFilePath());

    QCOMPARE(vault.changePassphrase(makeSecret("NotTheOldPass99!"), makeSecret(newPass),
                                    JweVault::kMinIterations).status,
             VaultStatus::IncorrectPassphrase);
    const VaultResult res = vault.changePassphrase(makeSecret(oldPass), makeSecret(newPass),
                                                   JweVault::kMinIterations);
    QVERIFY2(res.ok(), qPrintable(res.errorMessage));
    const QByteArray after = readAll(vault.vaultFilePath());
    QVERIFY(before != after);
    QVERIFY(!after.contains("Persisted across re-encryption"));

    vault.lockVault();
    QCOMPARE(vault.unlockVault(makeSecret(oldPass)).status, VaultStatus::IncorrectPassphrase);
    const VaultResult unlockRes = vault.unlockVault(makeSecret(newPass));
    QVERIFY2(unlockRes.ok(), qPrintable(unlockRes.errorMessage));

    MoodRepository moodRepo(vault.store());
    const auto loaded = moodRepo.findById(entryId);
    QVERIFY(loaded.has_value());
    QCOMPARE(loaded->note, QStringLiteral("Persisted across re-encryption"));
}

void TestJweInterop::testBackupExportImportRoundTripAndTamperRejection() {
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    const char* vaultPass = "ActiveVaultPass2026!";
    const QString backupPath = tmpDir.filePath(QStringLiteral("vault_backup.jwe"));

    VaultService vault(tmpDir.path());
    QVERIFY(vault.createVault(makeSecret(vaultPass), QStringLiteral("BackupUser"),
                              JweVault::kMinIterations).ok());

    qint64 originalId = 0;
    {
        MoodRepository moodRepo(vault.store());
        MoodEntry entry;
        entry.moodKey = QStringLiteral("happy");
        entry.valence = 2;
        entry.note = QStringLiteral("Original row before backup");
        entry.createdAt = 1773000300000LL;
        entry.tzOffsetMin = 60;
        originalId = moodRepo.insert(entry);
        QVERIFY(originalId > 0);
        QCOMPARE(moodRepo.totalCount(), 1);
    }

    const VaultResult exportRes = vault.exportBackup(backupPath);
    QVERIFY2(exportRes.ok(), qPrintable(exportRes.errorMessage));
    QVERIFY(QFile::exists(backupPath));
    QCOMPARE(readAll(backupPath), readAll(vault.vaultFilePath()));

    {
        MoodRepository moodRepo(vault.store());
        MoodEntry extra;
        extra.moodKey = QStringLiteral("sad");
        extra.valence = -2;
        extra.note = QStringLiteral("Post-backup live mutation");
        extra.createdAt = 1773000400000LL;
        extra.tzOffsetMin = 60;
        QVERIFY(moodRepo.insert(extra) > 0);
        QCOMPARE(moodRepo.totalCount(), 2);
    }

    // Wrong backup passphrase must not replace the live vault.
    QCOMPARE(vault.importBackup(backupPath, makeSecret("DefinitelyWrongPass!")).status,
             VaultStatus::IncorrectPassphrase);
    {
        MoodRepository stillLive(vault.store());
        QCOMPARE(stillLive.totalCount(), 2);
    }

    const VaultResult importRes = vault.importBackup(backupPath, makeSecret(vaultPass));
    QVERIFY2(importRes.ok(), qPrintable(importRes.errorMessage));
    QVERIFY(vault.isUnlocked());
    {
        MoodRepository moodRepo(vault.store());
        QCOMPARE(moodRepo.totalCount(), 1);
        const auto restored = moodRepo.findById(originalId);
        QVERIFY(restored.has_value());
        QCOMPARE(restored->note, QStringLiteral("Original row before backup"));
    }

    // Live vault and backup are byte-identical encrypted JWE files.
    QCOMPARE(readAll(vault.vaultFilePath()), readAll(backupPath));

    const QByteArray validBackupBytes = readAll(backupPath);
    QVERIFY(validBackupBytes.size() > 128);

    // Tamper inside ciphertext payload.
    {
        QByteArray tampered = validBackupBytes;
        const int idx = tampered.indexOf("\"ciphertext\":\"") + 14;
        tampered[idx] = (tampered.at(idx) == 'A') ? 'B' : 'A';
        const QString path = tmpDir.filePath(QStringLiteral("tampered_payload.jwe"));
        QVERIFY(writeAll(path, tampered));
        QVERIFY(!vault.importBackup(path, makeSecret(vaultPass)).ok());
    }
    // Tamper protected header JSON.
    {
        QJsonObject env = QJsonDocument::fromJson(validBackupBytes).object();
        env.insert(QStringLiteral("protected"), QStringLiteral("eyJhbGciOiJub25lIn0"));
        const QString path = tmpDir.filePath(QStringLiteral("tampered_header.jwe"));
        QVERIFY(writeAll(path, QJsonDocument(env).toJson(QJsonDocument::Compact)));
        QVERIFY(!vault.importBackup(path, makeSecret(vaultPass)).ok());
    }
    // Truncated/garbage file.
    {
        const QString path = tmpDir.filePath(QStringLiteral("garbage.jwe"));
        QVERIFY(writeAll(path, QByteArray("not a jwe")));
        QVERIFY(!vault.importBackup(path, makeSecret(vaultPass)).ok());
    }

    // Live vault remains intact after failed imports.
    QVERIFY(vault.isUnlocked());
    MoodRepository moodRepoFinal(vault.store());
    QCOMPARE(moodRepoFinal.totalCount(), 1);
    const auto finalRow = moodRepoFinal.findById(originalId);
    QVERIFY(finalRow.has_value());
    QCOMPARE(finalRow->note, QStringLiteral("Original row before backup"));
}

void TestJweInterop::testRestoreBackupToNewVaultFile() {
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    const char* pass = "RestoreBackupPass2026!";
    const QString backupPath = tmpDir.filePath(QStringLiteral("restore_source.jwe"));
    const QString restoredPath = tmpDir.filePath(QStringLiteral("restored-vault.jwe"));
    qint64 entryId = 0;

    {
        VaultService first(tmpDir.path());
        first.setVaultFilePath(tmpDir.filePath(QStringLiteral("first.jwe")));
        QVERIFY(first.createVault(makeSecret(pass), QStringLiteral("RestoreUser"),
                                  JweVault::kMinIterations).ok());
        MoodRepository moods(first.store());
        MoodEntry entry;
        entry.moodKey = QStringLiteral("grateful");
        entry.valence = 2;
        entry.note = QStringLiteral("Restored backup entry");
        entry.createdAt = 1773000500000LL;
        entry.tzOffsetMin = 360;
        entryId = moods.insert(entry);
        QVERIFY(entryId > 0);
        QVERIFY(first.exportBackup(backupPath).ok());
        first.lockVault();
    }

    VaultService second(tmpDir.path());
    const VaultResult restoreRes = second.importBackupToVaultFile(
        backupPath, makeSecret(pass), restoredPath);
    QVERIFY2(restoreRes.ok(), qPrintable(restoreRes.errorMessage));
    QVERIFY(second.isUnlocked());
    QCOMPARE(QDir::cleanPath(second.vaultFilePath()), QDir::cleanPath(restoredPath));
    QCOMPARE(readAll(restoredPath), readAll(backupPath));
    {
        MoodRepository moods(second.store());
        const auto loaded = moods.findById(entryId);
        QVERIFY(loaded.has_value());
        QCOMPARE(loaded->note, QStringLiteral("Restored backup entry"));
    }

    second.lockVault();
    QCOMPARE(second.unlockVault(makeSecret("WrongRestorePass1!")).status,
             VaultStatus::IncorrectPassphrase);
    QVERIFY(second.unlockVault(makeSecret(pass)).ok());
}

void TestJweInterop::testUiPrefsLiveInAuthenticatedProtectedHeader() {
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    const char* pass = "UiPrefsVaultPass2026!";
    {
        VaultService vault(tmpDir.path());
        QVERIFY(vault.createVault(makeSecret(pass), QStringLiteral("UiUser"),
                                  JweVault::kMinIterations).ok());
        VaultUiPrefs prefs;
        prefs.theme = QStringLiteral("dark");
        prefs.language = QStringLiteral("bn");
        prefs.textScale = 130;
        QVERIFY(vault.updateUiPrefs(prefs));
        QCOMPARE(vault.readUiPrefs().theme, QStringLiteral("dark"));
        QCOMPARE(vault.readUiPrefs().textScale, 130);
        vault.lockVault();
    }

    // Readable before unlock so the lock screen can match the stored theme...
    {
        VaultService locked(tmpDir.path());
        const VaultUiPrefs pre = locked.readUiPrefs();
        QCOMPARE(pre.theme, QStringLiteral("dark"));
        QCOMPARE(pre.language, QStringLiteral("bn"));
        QCOMPARE(pre.textScale, 130);

        // ...but locked prefs cannot be written.
        VaultUiPrefs changed = pre;
        changed.theme = QStringLiteral("light");
        QVERIFY(!locked.updateUiPrefs(changed));

        QVERIFY(locked.unlockVault(makeSecret(pass)).ok());
        QCOMPARE(locked.readUiPrefs().theme, QStringLiteral("dark"));
    }

    // The protected header (including UI prefs) is authenticated: tampering
    // with ui prefs makes decryption fail.
    const QString path = QDir(tmpDir.path()).filePath(QStringLiteral("moodboost.jwe"));
    QJsonObject env = QJsonDocument::fromJson(readAll(path)).object();
    QJsonObject header = decodeProtectedHeader(env);
    QJsonObject ui = header.value(QStringLiteral("ui")).toObject();
    ui.insert(QStringLiteral("theme"), QStringLiteral("light"));
    header.insert(QStringLiteral("ui"), ui);
    env.insert(QStringLiteral("protected"),
               QString::fromLatin1(QJsonDocument(header).toJson(QJsonDocument::Compact).toBase64(
                   QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)));
    QVERIFY(writeAll(path, QJsonDocument(env).toJson(QJsonDocument::Compact)));
    VaultService tampered(tmpDir.path());
    QVERIFY(!tampered.unlockVault(makeSecret(pass)).ok());
}

void TestJweInterop::testMalformedAndLegacyFilesAreRejected() {
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    const QString vaultPath = QDir(tmpDir.path()).filePath(QStringLiteral("moodboost.jwe"));

    // Old plaintext SQLite-looking database is not accepted.
    QVERIFY(writeAll(vaultPath, QByteArray("SQLite format 3\0legacy", 23)));
    {
        VaultService vault(tmpDir.path());
        const VaultResult res = vault.unlockVault(makeSecret("SomeStrongPass123!"));
        QVERIFY(!res.ok());
        QVERIFY(!vault.isUnlocked());
    }
    // Old meta JSON is not accepted.
    QVERIFY(writeAll(vaultPath, QByteArray("{\"format\":2,\"kdf\":\"argon2id\"}")));
    {
        VaultService vault(tmpDir.path());
        QVERIFY(!vault.unlockVault(makeSecret("SomeStrongPass123!")).ok());
    }
    // Truncated/empty file.
    QVERIFY(writeAll(vaultPath, QByteArray()));
    {
        VaultService vault(tmpDir.path());
        QVERIFY(!vault.unlockVault(makeSecret("SomeStrongPass123!")).ok());
    }
    // Random bytes.
    QVERIFY(writeAll(vaultPath, QByteArray(256, '\x5A')));
    {
        VaultService vault(tmpDir.path());
        QVERIFY(!vault.unlockVault(makeSecret("SomeStrongPass123!")).ok());
    }
}

void TestJweInterop::testPayloadSchemaHasNoAiChatCollections() {
    QJsonObject doc = VaultStore::createEmptyDocument(QStringLiteral("SchemaUser"));
    QCOMPARE(doc.value(QStringLiteral("schemaVersion")).toInt(), 1);
    for (const QString& key : {QStringLiteral("moods"), QStringLiteral("tasks"),
                               QStringLiteral("gratitude"), QStringLiteral("feedback"),
                               QStringLiteral("cachedContent"), QStringLiteral("contentHistory"),
                               QStringLiteral("gameStats"), QStringLiteral("achievements")}) {
        QVERIFY2(doc.value(key).isArray(), qPrintable(key));
    }
    QVERIFY(doc.value(QStringLiteral("settings")).isObject());
    for (const QString& forbidden : {QStringLiteral("aiConversations"), QStringLiteral("aiMessages"),
                                     QStringLiteral("aiChat"), QStringLiteral("torChatMessages"),
                                     QStringLiteral("ai_chat")}) {
        QVERIFY2(!doc.contains(forbidden), qPrintable(forbidden));
    }

    bool migrated = true;
    QString err;
    QVERIFY2(VaultStore::normalizeDocument(doc, &migrated, &err), qPrintable(err));
    QVERIFY(!migrated);
    doc.insert(QStringLiteral("schemaVersion"), VaultStore::kSchemaVersion + 1);
    QVERIFY(!VaultStore::normalizeDocument(doc, &migrated, &err));
}

void TestJweInterop::testGoldenFixtureDecrypts() {
    // Golden fixture: produced by the ported Android JweVault code (same
    // source as desktop) from fixtures/golden-payload.json. Desktop must
    // decrypt this file and Android must decrypt a desktop-produced copy;
    // the payload comparison is exact (QJsonObject equality).
    const QString fixturePath = QFINDTESTDATA("fixtures/golden-vault.jwe");
    QVERIFY2(!fixturePath.isEmpty(), "golden-vault.jwe fixture not found");
    const QString payloadPath = QFINDTESTDATA("fixtures/golden-payload.json");
    QVERIFY2(!payloadPath.isEmpty(), "golden-payload.json fixture not found");

    const QByteArray fileBytes = readAll(fixturePath);
    QVERIFY(!fileBytes.isEmpty());
    const QJsonObject expectedPayload =
        QJsonDocument::fromJson(readAll(payloadPath)).object();
    QVERIFY(!expectedPayload.isEmpty());

    const SecureByteBuffer pass = makeSecret("GoldenFixturePass2026!");
    const JweDecryptResult decrypted = JweVault::decrypt(fileBytes, pass);
    QVERIFY2(decrypted.ok(), qPrintable(decrypted.errorMessage));
    QCOMPARE(decrypted.payload, expectedPayload);
    QCOMPARE(decrypted.pbkdf2Iterations, JweVault::kMinIterations);
    QCOMPARE(decrypted.uiPrefs.theme, QStringLiteral("dark"));
    QCOMPARE(decrypted.uiPrefs.language, QStringLiteral("bn"));
    QCOMPARE(decrypted.uiPrefs.textScale, 130);

    // The fixture also unlocks through VaultService (normalizeDocument path)
    // when installed as <dataDir>/moodboost.jwe.
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());
    QVERIFY(writeAll(QDir(tmpDir.path()).filePath(QStringLiteral("moodboost.jwe")), fileBytes));
    VaultService vault(tmpDir.path());
    QCOMPARE(vault.unlockVault(makeSecret("WrongGoldenPass2026!")).status,
             VaultStatus::IncorrectPassphrase);
    QVERIFY2(vault.unlockVault(makeSecret("GoldenFixturePass2026!")).ok(),
             "golden fixture must unlock via VaultService");
    QCOMPARE(vault.store().document(), expectedPayload);
    vault.lockVault();

    // Wrong passphrase and single-character ciphertext tamper are rejected.
    QCOMPARE(JweVault::decrypt(fileBytes, makeSecret("WrongGoldenPass2026!")).status,
             JweStatus::IncorrectPassphrase);
    QByteArray tampered = fileBytes;
    const int cipherIdx = tampered.indexOf("\"ciphertext\":\"");
    QVERIFY(cipherIdx >= 0);
    const int valuePos = cipherIdx + 14;
    tampered[valuePos] = (tampered.at(valuePos) == 'A') ? 'B' : 'A';
    QVERIFY(!JweVault::decrypt(tampered, pass).ok());
}

QTEST_MAIN(TestJweInterop)
#include "tst_jwe_interop.moc"

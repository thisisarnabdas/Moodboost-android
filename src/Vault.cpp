// SPDX-License-Identifier: GPL-3.0-or-later
#include "Vault.h"

#include "Database.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <QtEndian>
#include <botan/pwdhash.h>
#include <botan/system_rng.h>
#include <sqlite3.h>
#include <algorithm>
#include <cstring>

namespace {

constexpr quint32 kMaxHeaderBytes = 65536;
constexpr char kBackupMagic[4] = {'M', 'B', 'B', 'K'};
constexpr quint16 kBackupFormatVersion = 1;
constexpr uint32_t kMinMemoryKib = 65536;
constexpr uint32_t kMaxMemoryKib = 2097152;
constexpr uint32_t kMinIterations = 2;
constexpr int kSaltBytes = 16;
constexpr int kKeyBytes = 32;

bool fail(QString *err, const QString &message) {
    if (err) {
        *err = message;
    }
    return false;
}

QString escapedPath(const QString &path) {
    QString out = path;
    out.replace(QLatin1Char('\''), QStringLiteral("''"));
    return out;
}

QString keyHex(const QByteArray &key) {
    return QString::fromLatin1(key.toHex());
}

bool execSql(sqlite3 *db, const QString &sql, QString *err) {
    char *errMsg = nullptr;
    const int rc = sqlite3_exec(db, sql.toUtf8().constData(), nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        if (err) {
            *err = errMsg ? QString::fromUtf8(errMsg) : QStringLiteral("sqlite error %1").arg(rc);
        }
        if (errMsg) {
            sqlite3_free(errMsg);
        }
        return false;
    }
    if (errMsg) {
        sqlite3_free(errMsg);
    }
    return true;
}

enum class OpenResult { Ok, IncorrectPassphrase, IoError };

// Opens an encrypted DB with a raw key and probes sqlite_master.
// Caller owns the returned handle (nullptr on failure).
sqlite3 *openEncryptedHandle(const QString &path, const QByteArray &rawKey,
                             OpenResult &result, QString *err) {
    result = OpenResult::IoError;
    sqlite3 *db = nullptr;
    if (sqlite3_open_v2(path.toUtf8().constData(), &db,
                        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
        if (err) {
            *err = db ? QString::fromUtf8(sqlite3_errmsg(db)) : QStringLiteral("Could not open vault database.");
        }
        if (db) {
            sqlite3_close(db);
        }
        return nullptr;
    }
    QString execErr;
    const bool keyOk = execSql(db, QStringLiteral("PRAGMA key = \"x'%1'\";").arg(keyHex(rawKey)), &execErr)
                       && execSql(db, QStringLiteral("PRAGMA cipher_memory_security = ON;"), nullptr)
                       && execSql(db, QStringLiteral("PRAGMA secure_delete = ON;"), nullptr)
                       && execSql(db, QStringLiteral("PRAGMA temp_store = MEMORY;"), nullptr);
    if (!keyOk) {
        sqlite3_close(db);
        if (err) {
            *err = execErr;
        }
        return nullptr;
    }
    sqlite3_stmt *probe = nullptr;
    int rc = sqlite3_prepare_v2(db, "SELECT count(*) FROM sqlite_master;", -1, &probe, nullptr);
    if (rc == SQLITE_OK) {
        rc = sqlite3_step(probe);
    }
    if (probe) {
        sqlite3_finalize(probe);
    }
    if (rc != SQLITE_ROW) {
        const QString msg = QString::fromUtf8(sqlite3_errmsg(db));
        sqlite3_close(db);
        result = (rc == SQLITE_NOTADB) ? OpenResult::IncorrectPassphrase : OpenResult::IoError;
        if (err) {
            *err = (rc == SQLITE_NOTADB) ? QStringLiteral("Incorrect passphrase") : msg;
        }
        return nullptr;
    }
    result = OpenResult::Ok;
    return db;
}

bool checkCipherIntegrity(sqlite3 *db, QString *err) {
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db, "PRAGMA cipher_integrity_check;", -1, &stmt, nullptr) != SQLITE_OK) {
        return fail(err, QStringLiteral("Cipher integrity check could not run."));
    }
    const int rc = sqlite3_step(stmt);
    bool ok = true;
    if (rc == SQLITE_ROW) {
        const unsigned char *txt = sqlite3_column_text(stmt, 0);
        if (err) {
            *err = QStringLiteral("Cipher integrity check failed: %1")
                       .arg(txt ? QString::fromUtf8(reinterpret_cast<const char *>(txt)) : QStringLiteral("unknown"));
        }
        ok = false;
    }
    sqlite3_finalize(stmt);
    return ok;
}

QJsonObject kdfToJson(const Vault::KdfParams &kdf) {
    QJsonObject obj;
    obj.insert(QStringLiteral("kdf"), kdf.kdf);
    obj.insert(QStringLiteral("m_kib"), static_cast<qint64>(kdf.mKib));
    obj.insert(QStringLiteral("t"), static_cast<qint64>(kdf.t));
    obj.insert(QStringLiteral("p"), static_cast<qint64>(kdf.p));
    obj.insert(QStringLiteral("salt"), QString::fromLatin1(kdf.salt.toBase64()));
    return obj;
}

bool kdfFromJson(const QJsonObject &obj, Vault::KdfParams &out, QString *errorOut) {
    out.kdf = obj.value(QStringLiteral("kdf")).toString(QStringLiteral("argon2id"));
    const qint64 m = obj.value(QStringLiteral("m_kib")).toInteger(-1);
    const qint64 t = obj.value(QStringLiteral("t")).toInteger(-1);
    const qint64 p = obj.value(QStringLiteral("p")).toInteger(-1);
    if (m <= 0 || t <= 0 || p <= 0) {
        return fail(errorOut, QStringLiteral("Missing or non-positive Argon2id parameters."));
    }
    out.mKib = static_cast<uint32_t>(m);
    out.t = static_cast<uint32_t>(t);
    out.p = static_cast<uint32_t>(p);
    const QByteArray saltB64 = obj.value(QStringLiteral("salt")).toString().toLatin1();
    const auto decoded = QByteArray::fromBase64Encoding(saltB64, QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded) {
        return fail(errorOut, QStringLiteral("Invalid base64 salt in metadata."));
    }
    out.salt = *decoded;
    return Vault::validateParams(out, errorOut);
}

bool exportEncryptedCopy(sqlite3 *liveHandle, const QString &destPath, const QByteArray &destKey, QString *err) {
    QFile::remove(destPath);
    const QString attach = QStringLiteral("ATTACH DATABASE '%1' AS mb_export_db KEY \"x'%2'\";")
                               .arg(escapedPath(destPath), keyHex(destKey));
    if (!execSql(liveHandle, attach, err)) {
        return false;
    }
    bool ok = execSql(liveHandle, QStringLiteral("SELECT sqlcipher_export('mb_export_db');"), err);
    if (ok) {
        const int userVer = Database::readUserVersion(liveHandle);
        ok = execSql(liveHandle, QStringLiteral("PRAGMA mb_export_db.user_version = %1;").arg(userVer), err);
    }
    const bool detachOk = execSql(liveHandle, QStringLiteral("DETACH DATABASE mb_export_db;"), err);
    if (!ok || !detachOk) {
        QFile::remove(destPath);
        return false;
    }
    return true;
}

struct BackupHeader {
    Vault::KdfParams kdf;
    bool ok = false;
    QString error;
};

BackupHeader parseBackupHeader(QFile &src) {
    BackupHeader out;
    char magic[4]{};
    quint16 fmtBe = 0;
    quint32 lenBe = 0;
    if (src.read(magic, 4) != 4 || std::memcmp(magic, kBackupMagic, 4) != 0
        || src.read(reinterpret_cast<char *>(&fmtBe), sizeof(fmtBe)) != static_cast<qint64>(sizeof(fmtBe))
        || src.read(reinterpret_cast<char *>(&lenBe), sizeof(lenBe)) != static_cast<qint64>(sizeof(lenBe))) {
        out.error = QStringLiteral("Not a valid Moodboost .mbbackup file.");
        return out;
    }
    const quint16 fmt = qFromBigEndian<quint16>(fmtBe);
    const quint32 headerLen = qFromBigEndian<quint32>(lenBe);
    if (fmt != kBackupFormatVersion || headerLen == 0 || headerLen > kMaxHeaderBytes) {
        out.error = QStringLiteral("Unsupported or corrupted .mbbackup header.");
        return out;
    }
    const QByteArray headerBytes = src.read(headerLen);
    if (static_cast<quint32>(headerBytes.size()) != headerLen) {
        out.error = QStringLiteral("Truncated .mbbackup header.");
        return out;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(headerBytes);
    if (!doc.isObject()) {
        out.error = QStringLiteral("Invalid JSON header in .mbbackup.");
        return out;
    }
    if (!kdfFromJson(doc.object(), out.kdf, &out.error)) {
        return out;
    }
    out.ok = true;
    return out;
}

bool extractPayload(QFile &src, const QString &tempPath, QString *err) {
    QFile::remove(tempPath);
    QFile tmpOut(tempPath);
    if (!tmpOut.open(QIODevice::WriteOnly)) {
        return fail(err, QStringLiteral("Failed to create a temporary import file."));
    }
    QByteArray chunk(65536, Qt::Uninitialized);
    qint64 total = 0;
    bool ok = true;
    while (!src.atEnd()) {
        const qint64 n = src.read(chunk.data(), chunk.size());
        ok = n >= 0 && tmpOut.write(chunk.constData(), n) == n;
        total += n;
        if (!ok) {
            break;
        }
    }
    tmpOut.close();
    if (!ok) {
        QFile::remove(tempPath);
        return fail(err, QStringLiteral("Failed reading backup payload."));
    }
    if (total < 1024) {
        QFile::remove(tempPath);
        return fail(err, QStringLiteral("Backup database payload is empty or truncated."));
    }
    if (!Database::isEncryptedOnDisk(tempPath)) {
        QFile::remove(tempPath);
        return fail(err, QStringLiteral("Backup payload is not encrypted."));
    }
    return true;
}

} // namespace

Vault::Vault()
    : m_dataDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)) {
    QDir().mkpath(m_dataDir);
}

QString Vault::databasePath() const {
    return QDir(m_dataDir).filePath(QStringLiteral("moodboost.db"));
}

QString Vault::metaPath() const {
    return QDir(m_dataDir).filePath(QStringLiteral("vault.meta"));
}

bool Vault::vaultExists() const {
    return QFileInfo::exists(metaPath()) && QFileInfo::exists(databasePath());
}

void Vault::scrub(QByteArray &buf) {
    if (!buf.isEmpty()) {
        volatile unsigned char *p = reinterpret_cast<volatile unsigned char *>(buf.data());
        for (int i = 0; i < buf.size(); ++i) {
            p[i] = 0;
        }
    }
    buf.clear();
    buf.squeeze();
}

Vault::KdfParams Vault::createDefaultParams() {
    KdfParams p;
    p.salt = generateSalt(kSaltBytes);
    return p;
}

QByteArray Vault::generateSalt(int bytes) {
    QByteArray salt(bytes, '\0');
    Botan::system_rng().randomize(reinterpret_cast<uint8_t *>(salt.data()), static_cast<size_t>(bytes));
    return salt;
}

bool Vault::validateParams(const KdfParams &params, QString *errorOut) {
    if (params.kdf.compare(QStringLiteral("argon2id"), Qt::CaseInsensitive) != 0) {
        return fail(errorOut, QStringLiteral("Unsupported KDF algorithm in vault metadata."));
    }
    if (params.mKib < kMinMemoryKib) {
        return fail(errorOut, QStringLiteral("Argon2id memory parameter below minimum security floor (64 MiB)."));
    }
    if (params.mKib > kMaxMemoryKib) {
        return fail(errorOut, QStringLiteral("Argon2id memory parameter exceeds maximum allowed threshold."));
    }
    if (params.t < kMinIterations || params.t > 64) {
        return fail(errorOut, QStringLiteral("Argon2id iteration count outside safe range."));
    }
    if (params.p < 1 || params.p > 32) {
        return fail(errorOut, QStringLiteral("Argon2id parallelism parameter outside safe range."));
    }
    if (params.salt.size() != kSaltBytes) {
        return fail(errorOut, QStringLiteral("Invalid Argon2id salt length (expected 16 bytes)."));
    }
    return true;
}

QByteArray Vault::deriveKey(const QString &passphrase, const KdfParams &params) {
    if (!validateParams(params, nullptr)) {
        return {};
    }
    try {
        auto family = Botan::PasswordHashFamily::create_or_throw("Argon2id");
        auto hasher = family->from_params(params.mKib, params.t, params.p);
        QByteArray out(kKeyBytes, '\0');
        const QByteArray passUtf8 = passphrase.toUtf8();
        hasher->derive_key(reinterpret_cast<uint8_t *>(out.data()), out.size(),
                           passUtf8.constData(), passUtf8.size(),
                           reinterpret_cast<const uint8_t *>(params.salt.constData()),
                           static_cast<size_t>(params.salt.size()));
        return out;
    } catch (...) {
        return {};
    }
}

int Vault::evaluatePassphraseStrength(const QString &passphrase, QString *feedbackOut) {
    const int len = passphrase.size();
    if (len == 0) {
        if (feedbackOut) {
            *feedbackOut = QStringLiteral("Enter a master passphrase (at least 10 characters).");
        }
        return 0;
    }
    bool hasLower = false, hasUpper = false, hasDigit = false, hasSymbol = false;
    for (QChar ch : passphrase) {
        hasLower = hasLower || ch.isLower();
        hasUpper = hasUpper || ch.isUpper();
        hasDigit = hasDigit || ch.isDigit();
        hasSymbol = hasSymbol || !(ch.isLetterOrNumber());
    }
    const int classes = (hasLower ? 1 : 0) + (hasUpper ? 1 : 0) + (hasDigit ? 1 : 0) + (hasSymbol ? 1 : 0);
    if (len < 10) {
        if (feedbackOut) {
            *feedbackOut = QStringLiteral("Too short. Minimum 10 characters required.");
        }
        return std::min(35, len * 3);
    }
    int score = 40 + std::min(40, (len - 10) * 4) + classes * 5;
    score = std::clamp(score, 0, 100);
    if (feedbackOut) {
        if (score >= 80) {
            *feedbackOut = QStringLiteral("Strong password.");
        } else if (score >= 60) {
            *feedbackOut = QStringLiteral("Good password. Longer phrases make it even stronger.");
        } else {
            *feedbackOut = QStringLiteral("Acceptable length. Mix words, numbers, or symbols for extra strength.");
        }
    }
    return score;
}

QByteArray Vault::serializeMeta(const Meta &meta) const {
    QJsonObject root;
    root.insert(QStringLiteral("format"), meta.format);
    root.insert(QStringLiteral("kdf"), meta.main.kdf);
    root.insert(QStringLiteral("m_kib"), static_cast<qint64>(meta.main.mKib));
    root.insert(QStringLiteral("t"), static_cast<qint64>(meta.main.t));
    root.insert(QStringLiteral("p"), static_cast<qint64>(meta.main.p));
    root.insert(QStringLiteral("salt"), QString::fromLatin1(meta.main.salt.toBase64()));
    if (meta.hasPending) {
        root.insert(QStringLiteral("pending"), kdfToJson(meta.pending));
    } else {
        root.insert(QStringLiteral("pending"), QJsonValue::Null);
    }
    QJsonObject ui;
    ui.insert(QStringLiteral("theme"), meta.ui.theme);
    ui.insert(QStringLiteral("language"), meta.ui.language);
    ui.insert(QStringLiteral("text_scale"), std::clamp(meta.ui.textScale, 85, 150));
    root.insert(QStringLiteral("ui"), ui);
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool Vault::parseMeta(const QByteArray &raw, Meta &out, QString *errorOut) const {
    const QJsonDocument doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject()) {
        return fail(errorOut, QStringLiteral("Corrupted vault.meta JSON."));
    }
    const QJsonObject root = doc.object();
    const int fmt = root.value(QStringLiteral("format")).toInt(-1);
    if (fmt != 2) {
        return fail(errorOut, QStringLiteral("Unsupported vault.meta format version."));
    }
    out.format = fmt;
    if (!kdfFromJson(root, out.main, errorOut)) {
        return false;
    }
    const QJsonValue pendingVal = root.value(QStringLiteral("pending"));
    if (!pendingVal.isNull() && !pendingVal.isUndefined()) {
        if (!pendingVal.isObject()) {
            return fail(errorOut, QStringLiteral("Invalid pending KDF structure in vault.meta."));
        }
        if (!kdfFromJson(pendingVal.toObject(), out.pending, errorOut)) {
            return false;
        }
        out.hasPending = true;
    } else {
        out.hasPending = false;
    }
    const QJsonObject uiObj = root.value(QStringLiteral("ui")).toObject();
    out.ui.theme = uiObj.value(QStringLiteral("theme")).toString(QStringLiteral("system"));
    out.ui.language = uiObj.value(QStringLiteral("language")).toString(QStringLiteral("en"));
    out.ui.textScale = std::clamp(uiObj.value(QStringLiteral("text_scale")).toInt(100), 85, 150);
    return true;
}

bool Vault::loadMeta(Meta &out, QString *errorOut) const {
    QFile file(metaPath());
    if (!file.open(QIODevice::ReadOnly)) {
        return fail(errorOut, QStringLiteral("Unable to open vault.meta."));
    }
    return parseMeta(file.readAll(), out, errorOut);
}

bool Vault::saveMeta(const Meta &meta, QString *errorOut) const {
    const QByteArray payload = serializeMeta(meta);
    // Avoid rewriting identical meta (matches desktop): needless churn
    // makes external file-sync tools retransmit the vault pair.
    {
        QFile existing(metaPath());
        if (existing.open(QIODevice::ReadOnly) && existing.readAll() == payload) {
            return true;
        }
    }
    QDir().mkpath(m_dataDir);
    QSaveFile saveFile(metaPath());
    if (!saveFile.open(QIODevice::WriteOnly)) {
        return fail(errorOut, QStringLiteral("Could not write vault.meta."));
    }
    if (saveFile.write(payload) != payload.size() || !saveFile.commit()) {
        return fail(errorOut, QStringLiteral("Could not write vault.meta."));
    }
    return true;
}

Vault::UiPrefs Vault::readUiPrefs() const {
    Meta meta;
    if (!loadMeta(meta, nullptr)) {
        return {};
    }
    return meta.ui;
}

bool Vault::saveUiPrefs(const UiPrefs &prefs, QString *errorOut) {
    Meta meta;
    if (QFileInfo::exists(metaPath())) {
        if (!loadMeta(meta, errorOut)) {
            return false;
        }
        meta.ui = prefs;
        meta.ui.textScale = std::clamp(meta.ui.textScale, 85, 150);
        if (!saveMeta(meta, errorOut)) {
            return false;
        }
    }
    return true;
}

void Vault::ensureSyncIgnoreFile() const {
    const QString dbPath = databasePath();
    const QString ignorePath = QDir(m_dataDir).filePath(QStringLiteral(".stignore"));
    if (QFileInfo::exists(ignorePath)) {
        return; // never overwrite user-owned sync rules
    }
    const QString base = QFileInfo(dbPath).fileName();
    const QString content = QStringLiteral(
        "// MoodBoost vault folder: transient SQLite files must never sync.\n"
        "// Sync the .db + .meta pair together, only while MoodBoost is locked/closed.\n"
        "(?d)%1-journal\n"
        "(?d)%1-wal\n"
        "(?d)%1-shm\n"
        "(?d)*.tmp\n")
                              .arg(base, base, base);
    QFile f(ignorePath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(content.toUtf8());
    }
}

void Vault::removeStaleSidecars() const {
    const QString dbPath = databasePath();
    for (const QString &suffix : {QStringLiteral("-journal"), QStringLiteral("-wal"), QStringLiteral("-shm")}) {
        QFile::remove(dbPath + suffix);
    }
}

QStringList Vault::recentVaultPaths() const {
    QStringList out;
    const QString recFile = QDir(m_dataDir).filePath(QStringLiteral("recent_vaults.json"));
    QFile f(recFile);
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        if (doc.isArray()) {
            for (const QJsonValue &v : doc.array()) {
                const QString p = QDir::cleanPath(v.toString().trimmed());
                if (!p.isEmpty() && QFileInfo::exists(p) && !out.contains(p, Qt::CaseInsensitive)) {
                    out.append(p);
                }
            }
        }
    }
    const QString defaultDb = QDir::cleanPath(databasePath());
    if (vaultExists() && !out.contains(defaultDb, Qt::CaseInsensitive)) {
        out.append(defaultDb);
    }
    return out;
}

void Vault::recordRecentVault(const QString &dbFilePath) const {
    const QString clean = QDir::cleanPath(QFileInfo(dbFilePath).absoluteFilePath());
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
    for (const QString &p : list) {
        arr.append(p);
    }
    QDir().mkpath(m_dataDir);
    QSaveFile sf(QDir(m_dataDir).filePath(QStringLiteral("recent_vaults.json")));
    if (sf.open(QIODevice::WriteOnly)) {
        sf.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
        sf.commit();
    }
}

bool Vault::createVault(Database &db, const QString &passphrase, const QString &displayName,
                        QByteArray &outKey, QString *errorOut) {
    lock();
    if (passphrase.size() < 10) {
        return fail(errorOut, QStringLiteral("Master passphrase must be at least 10 characters."));
    }
    Meta meta;
    meta.format = 2;
    meta.main = createDefaultParams();
    meta.ui = readUiPrefs();

    if (!validateParams(meta.main, errorOut)) {
        return false;
    }
    QByteArray key = deriveKey(passphrase, meta.main);
    if (key.size() != kKeyBytes) {
        return fail(errorOut, QStringLiteral("Argon2id key derivation failed."));
    }

    QDir().mkpath(m_dataDir);
    const QString dbPath = databasePath();
    QFile::remove(dbPath);
    QFile::remove(dbPath + QStringLiteral("-wal"));
    QFile::remove(dbPath + QStringLiteral("-shm"));
    QFile::remove(dbPath + QStringLiteral("-journal"));

    // Desktop parity: openEncrypted on the shared Database and keep it
    // open (no close/reopen round-trip).
    QString err;
    if (!db.openVaultFile(dbPath, key, &err)) {
        scrub(key);
        return fail(errorOut, err);
    }
    sqlite3 *handle = db.handle();
    bool ok = Database::applySchemaIfNeeded(handle, &err);
    if (ok) {
        ok = execSql(handle, QStringLiteral("BEGIN;"), &err);
    }
    if (ok && !displayName.trimmed().isEmpty()) {
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(handle, "INSERT OR REPLACE INTO app_settings(key, value) VALUES ('display_name', ?);",
                               -1, &stmt, nullptr) == SQLITE_OK) {
            const QByteArray nameUtf8 = displayName.trimmed().toUtf8();
            sqlite3_bind_text(stmt, 1, nameUtf8.constData(), nameUtf8.size(), SQLITE_TRANSIENT);
            ok = sqlite3_step(stmt) == SQLITE_DONE;
            sqlite3_finalize(stmt);
        } else {
            ok = false;
            err = QString::fromUtf8(sqlite3_errmsg(handle));
        }
    }
    if (ok) {
        ok = execSql(handle, QStringLiteral("INSERT OR REPLACE INTO app_settings(key, value) VALUES ('first_run_completed', '1');"), &err);
    }
    if (ok) {
        ok = execSql(handle, QStringLiteral("COMMIT;"), &err);
    } else {
        execSql(handle, QStringLiteral("ROLLBACK;"), nullptr);
    }
    if (!ok) {
        db.close();
        QFile::remove(dbPath);
        scrub(key);
        return fail(errorOut, err);
    }
    if (!saveMeta(meta, errorOut)) {
        db.close();
        QFile::remove(dbPath);
        scrub(key);
        return false;
    }
    m_activeKey = key;
    m_activeKdf = meta.main;
    m_consecutiveFailures = 0;
    m_backoffUntilUtcMs = 0;
    outKey = key;
    ensureSyncIgnoreFile();
    recordRecentVault(dbPath);
    return true;
}

int Vault::remainingBackoffSeconds() const {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_backoffUntilUtcMs <= now) {
        return 0;
    }
    return static_cast<int>((m_backoffUntilUtcMs - now + 999) / 1000);
}

bool Vault::unlock(Database &db, const QString &passphrase, QByteArray &outKey, QString *errorOut) {
    const int waitSec = remainingBackoffSeconds();
    if (waitSec > 0) {
        return fail(errorOut, QStringLiteral("Too many failed attempts. Please wait %1 seconds.").arg(waitSec));
    }
    lock();

    Meta meta;
    if (!loadMeta(meta, errorOut)) {
        return false;
    }
    if (!QFileInfo::exists(databasePath())) {
        return fail(errorOut, QStringLiteral("Encrypted vault database file is missing."));
    }
    if (!Database::isEncryptedOnDisk(databasePath())) {
        return fail(errorOut, QStringLiteral("Vault file is not an encrypted SQLCipher database."));
    }

    QString err;
    QByteArray candidateKey;
    OpenResult openStatus = OpenResult::IncorrectPassphrase;
    bool usedPending = false;

    // Desktop parity: tryOpenWithKdf opens the shared Database in place
    // and leaves it open on success (probe inside openVaultFile).
    auto tryOpenWithKdf = [&](const KdfParams &kdf, QByteArray &derivedOut, OpenResult &statusOut) -> bool {
        derivedOut = deriveKey(passphrase, kdf);
        if (derivedOut.size() != kKeyBytes) {
            statusOut = OpenResult::IoError;
            return false;
        }
        if (!db.openVaultFile(databasePath(), derivedOut, &err)) {
            statusOut = (err == QStringLiteral("Incorrect passphrase"))
                            ? OpenResult::IncorrectPassphrase
                            : OpenResult::IoError;
            return false;
        }
        if (!Database::applySchemaIfNeeded(db.handle(), &err)) {
            db.close();
            statusOut = OpenResult::IoError;
            return false;
        }
        statusOut = OpenResult::Ok;
        return true;
    };

    if (!tryOpenWithKdf(meta.main, candidateKey, openStatus)) {
        scrub(candidateKey);
        if (openStatus == OpenResult::IncorrectPassphrase && meta.hasPending) {
            if (tryOpenWithKdf(meta.pending, candidateKey, openStatus)) {
                usedPending = true;
            } else {
                scrub(candidateKey);
            }
        }
    }

    if (openStatus == OpenResult::IncorrectPassphrase) {
        ++m_consecutiveFailures;
        if (m_consecutiveFailures >= 5) {
            const int expShift = std::min(5, m_consecutiveFailures - 5);
            const int delaySec = std::min(30, 1 << expShift);
            m_backoffUntilUtcMs = QDateTime::currentMSecsSinceEpoch() + static_cast<qint64>(delaySec) * 1000LL;
        }
        return fail(errorOut, QStringLiteral("Incorrect passphrase"));
    }
    if (openStatus != OpenResult::Ok) {
        scrub(candidateKey);
        return fail(errorOut, err.isEmpty() ? QStringLiteral("Could not open the vault database.") : err);
    }

    if (usedPending && meta.hasPending) {
        meta.main = meta.pending;
        meta.hasPending = false;
        if (!saveMeta(meta, errorOut)) {
            db.close();
            scrub(candidateKey);
            return false;
        }
    } else if (!usedPending && meta.hasPending) {
        meta.hasPending = false;
        (void)saveMeta(meta, nullptr);
    }

    m_activeKey = candidateKey;
    m_activeKdf = meta.main;
    m_consecutiveFailures = 0;
    m_backoffUntilUtcMs = 0;
    outKey = candidateKey;
    ensureSyncIgnoreFile();
    recordRecentVault(databasePath());
    return true;
}

void Vault::lock() {
    scrub(m_activeKey);
    scrub(m_activeKdf.salt);
    m_activeKdf = KdfParams{};
}

bool Vault::verifyPassphrase(const QString &passphrase) const {
    if (m_activeKey.isEmpty()) {
        return false;
    }
    QByteArray derived = deriveKey(passphrase, m_activeKdf);
    bool match = derived.size() == m_activeKey.size();
    if (match) {
        volatile unsigned char diff = 0;
        for (int i = 0; i < derived.size(); ++i) {
            diff |= static_cast<unsigned char>(derived.at(i) ^ m_activeKey.at(i));
        }
        match = (diff == 0);
    }
    scrub(derived);
    return match;
}

bool Vault::prepareNewKey(const QString &currentPassphrase, const QString &newPassphrase,
                          KdfParams &outParams, QByteArray &outKey, QString *errorOut) {
    if (!isUnlocked()) {
        return fail(errorOut, QStringLiteral("Vault is currently locked."));
    }
    if (!verifyPassphrase(currentPassphrase)) {
        return fail(errorOut, QStringLiteral("Incorrect passphrase"));
    }
    if (newPassphrase.size() < 10) {
        return fail(errorOut, QStringLiteral("New passphrase must be at least 10 characters."));
    }
    outParams = createDefaultParams();
    if (!validateParams(outParams, errorOut)) {
        return false;
    }
    outKey = deriveKey(newPassphrase, outParams);
    if (outKey.size() != kKeyBytes) {
        return fail(errorOut, QStringLiteral("Failed to derive new key."));
    }
    return true;
}

bool Vault::applyNewKey(Database &db, const KdfParams &nextKdf, const QByteArray &nextKey,
                        QString *errorOut) {
    if (!isUnlocked() || !db.isOpen()) {
        return fail(errorOut, QStringLiteral("Vault is currently locked."));
    }
    Meta meta;
    if (!loadMeta(meta, errorOut)) {
        return false;
    }
    // Step 1: write pending meta (crash recovery via pending KDF on unlock)
    meta.hasPending = true;
    meta.pending = nextKdf;
    if (!saveMeta(meta, errorOut)) {
        return false;
    }
    // Step 2: PRAGMA rekey
    if (!db.rekey(nextKey, errorOut)) {
        meta.hasPending = false;
        (void)saveMeta(meta, nullptr);
        return false;
    }
    // Step 3: promote pending to main
    meta.main = nextKdf;
    meta.hasPending = false;
    const bool metaOk = saveMeta(meta, errorOut);
    scrub(m_activeKey);
    m_activeKey = nextKey;
    m_activeKdf = nextKdf;
    return metaOk;
}

bool Vault::exportBackup(Database &db, const QString &destPath,
                         const QString &backupPassphrase, QString *errorOut) {
    if (!isUnlocked() || !db.isOpen()) {
        return fail(errorOut, QStringLiteral("Vault must be unlocked before exporting a backup."));
    }
    if (backupPassphrase.size() < 10) {
        return fail(errorOut, QStringLiteral("Backup passphrase must be at least 10 characters."));
    }
    KdfParams backupKdf = createDefaultParams();
    if (!validateParams(backupKdf, errorOut)) {
        return false;
    }
    QByteArray backupKey = deriveKey(backupPassphrase, backupKdf);
    if (backupKey.size() != kKeyBytes) {
        scrub(backupKey);
        return fail(errorOut, QStringLiteral("Failed to derive backup key."));
    }
    const QString tmpCipherPath = QDir(m_dataDir).filePath(
        QStringLiteral("backup_export_%1.tmp").arg(QUuid::createUuid().toString(QUuid::Id128)));
    QString err;
    const bool exported = exportEncryptedCopy(db.handle(), tmpCipherPath, backupKey, &err);
    scrub(backupKey);
    if (!exported) {
        QFile::remove(tmpCipherPath);
        return fail(errorOut, err);
    }
    QFile tmpDbFile(tmpCipherPath);
    if (!tmpDbFile.open(QIODevice::ReadOnly)) {
        QFile::remove(tmpCipherPath);
        return fail(errorOut, QStringLiteral("Failed to read temporary encrypted backup."));
    }
    const QByteArray headerJson = QJsonDocument(kdfToJson(backupKdf)).toJson(QJsonDocument::Compact);
    const quint16 fmtBe = qToBigEndian<quint16>(kBackupFormatVersion);
    const quint32 lenBe = qToBigEndian<quint32>(static_cast<quint32>(headerJson.size()));
    QDir().mkpath(QFileInfo(destPath).absolutePath());
    QSaveFile out(destPath);
    if (!out.open(QIODevice::WriteOnly)) {
        tmpDbFile.close();
        QFile::remove(tmpCipherPath);
        return fail(errorOut, QStringLiteral("Cannot open destination backup path for writing."));
    }
    bool writeOk = out.write(kBackupMagic, 4) == 4
                   && out.write(reinterpret_cast<const char *>(&fmtBe), sizeof(fmtBe)) == static_cast<qint64>(sizeof(fmtBe))
                   && out.write(reinterpret_cast<const char *>(&lenBe), sizeof(lenBe)) == static_cast<qint64>(sizeof(lenBe))
                   && out.write(headerJson) == headerJson.size();
    QByteArray chunk(65536, Qt::Uninitialized);
    while (writeOk && !tmpDbFile.atEnd()) {
        const qint64 n = tmpDbFile.read(chunk.data(), chunk.size());
        writeOk = n >= 0 && out.write(chunk.constData(), n) == n;
    }
    tmpDbFile.close();
    QFile::remove(tmpCipherPath);
    if (!writeOk || !out.commit()) {
        return fail(errorOut, QStringLiteral("I/O error while writing the backup file."));
    }
    return true;
}

bool Vault::prepareImportRekeyed(const QString &sourcePath, const QString &backupPassphrase,
                                 QString &outTmpRekeyed, QString *errorOut) {
    if (!isUnlocked()) {
        return fail(errorOut, QStringLiteral("Vault must be unlocked before importing a backup."));
    }
    QFile src(sourcePath);
    if (!src.open(QIODevice::ReadOnly)) {
        return fail(errorOut, QStringLiteral("Cannot open backup file."));
    }
    const BackupHeader header = parseBackupHeader(src);
    if (!header.ok) {
        return fail(errorOut, header.error);
    }
    const QString tmpExtracted = QDir(m_dataDir).filePath(
        QStringLiteral("import_src_%1.tmp").arg(QUuid::createUuid().toString(QUuid::Id128)));
    outTmpRekeyed = QDir(m_dataDir).filePath(
        QStringLiteral("import_rekey_%1.tmp").arg(QUuid::createUuid().toString(QUuid::Id128)));
    if (!extractPayload(src, tmpExtracted, errorOut)) {
        return false;
    }
    src.close();

    QByteArray backupKey = deriveKey(backupPassphrase, header.kdf);
    QString err;
    OpenResult openRes = OpenResult::IoError;
    sqlite3 *staging = openEncryptedHandle(tmpExtracted, backupKey, openRes, &err);
    if (!staging) {
        scrub(backupKey);
        QFile::remove(tmpExtracted);
        return fail(errorOut, openRes == OpenResult::IncorrectPassphrase
                                  ? QStringLiteral("Incorrect backup passphrase or tampered header.") : err);
    }
    bool ok = checkCipherIntegrity(staging, &err);
    int schemaVer = -1;
    if (ok) {
        schemaVer = Database::readUserVersion(staging);
        if (schemaVer < 1 || schemaVer > 1) {
            ok = false;
            err = QStringLiteral("Backup schema version (%1) cannot be imported into this version (1).").arg(schemaVer);
        }
    }
    if (ok) {
        ok = exportEncryptedCopy(staging, outTmpRekeyed, m_activeKey, &err);
    }
    sqlite3_close(staging);
    scrub(backupKey);
    QFile::remove(tmpExtracted);
    if (!ok) {
        QFile::remove(outTmpRekeyed);
        return fail(errorOut, err);
    }
    return true;
}

bool Vault::applyImportedDb(Database &db, const QString &tmpRekeyed, QString *errorOut) {
    if (!isUnlocked()) {
        return fail(errorOut, QStringLiteral("Vault must be unlocked before importing a backup."));
    }
    const QString livePath = databasePath();
    const QString rollbackPath = livePath + QStringLiteral(".import_bak");
    db.close();
    QFile::remove(rollbackPath);
    if (QFileInfo::exists(livePath) && !QFile::rename(livePath, rollbackPath)) {
        (void)db.openVaultFile(livePath, m_activeKey, nullptr);
        QFile::remove(tmpRekeyed);
        return fail(errorOut, QStringLiteral("Could not swap active database file."));
    }
    if (!QFile::rename(tmpRekeyed, livePath)) {
        QFile::rename(rollbackPath, livePath);
        (void)db.openVaultFile(livePath, m_activeKey, nullptr);
        QFile::remove(tmpRekeyed);
        return fail(errorOut, QStringLiteral("Failed to move imported database into place."));
    }
    QString err;
    bool reopenOk = db.openVaultFile(livePath, m_activeKey, &err);
    if (reopenOk) {
        reopenOk = Database::applySchemaIfNeeded(db.handle(), &err);
    }
    if (!reopenOk) {
        db.close();
        QFile::remove(livePath);
        QFile::rename(rollbackPath, livePath);
        (void)db.openVaultFile(livePath, m_activeKey, nullptr);
        return fail(errorOut, err);
    }
    QFile::remove(rollbackPath);
    return true;
}

bool Vault::importBackupToVaultFile(Database &db, const QString &sourcePath, const QString &backupPassphrase,
                                    QByteArray &outKey, QString *errorOut) {
    QFile src(sourcePath);
    if (!src.open(QIODevice::ReadOnly)) {
        return fail(errorOut, QStringLiteral("Cannot open backup file."));
    }
    const BackupHeader header = parseBackupHeader(src);
    if (!header.ok) {
        return fail(errorOut, header.error);
    }
    const QString targetDb = databasePath();
    QDir().mkpath(m_dataDir);
    const QString tmpExtracted = QDir(m_dataDir).filePath(
        QStringLiteral("restore_src_%1.tmp").arg(QUuid::createUuid().toString(QUuid::Id128)));
    if (!extractPayload(src, tmpExtracted, errorOut)) {
        return false;
    }
    src.close();

    QByteArray backupKey = deriveKey(backupPassphrase, header.kdf);
    QString err;
    OpenResult openRes = OpenResult::IoError;
    sqlite3 *staging = openEncryptedHandle(tmpExtracted, backupKey, openRes, &err);
    if (!staging) {
        scrub(backupKey);
        QFile::remove(tmpExtracted);
        return fail(errorOut, openRes == OpenResult::IncorrectPassphrase
                                  ? QStringLiteral("Incorrect backup passphrase or tampered header.") : err);
    }
    bool ok = checkCipherIntegrity(staging, &err);
    int schemaVer = -1;
    if (ok) {
        schemaVer = Database::readUserVersion(staging);
        if (schemaVer < 1 || schemaVer > 1) {
            ok = false;
            err = QStringLiteral("Backup schema version (%1) cannot be imported into this version (1).").arg(schemaVer);
        }
    }
    sqlite3_close(staging);
    if (!ok) {
        scrub(backupKey);
        QFile::remove(tmpExtracted);
        return fail(errorOut, err);
    }

    const UiPrefs currentUi = readUiPrefs();
    lock();
    QFile::remove(targetDb);
    if (!QFile::rename(tmpExtracted, targetDb) && !QFile::copy(tmpExtracted, targetDb)) {
        scrub(backupKey);
        QFile::remove(tmpExtracted);
        return fail(errorOut, QStringLiteral("Failed to write restored vault database."));
    }
    QFile::remove(tmpExtracted);

    Meta newMeta;
    newMeta.format = 2;
    newMeta.main = header.kdf;
    newMeta.ui = currentUi;
    if (!saveMeta(newMeta, errorOut)) {
        scrub(backupKey);
        return false;
    }
    if (!db.openVaultFile(targetDb, backupKey, &err)
        || !Database::applySchemaIfNeeded(db.handle(), &err)) {
        db.close();
        scrub(backupKey);
        return fail(errorOut, err);
    }
    m_activeKey = backupKey;
    m_activeKdf = header.kdf;
    m_consecutiveFailures = 0;
    m_backoffUntilUtcMs = 0;
    outKey = backupKey;
    recordRecentVault(targetDb);
    ensureSyncIgnoreFile();
    return true;
}

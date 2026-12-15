// SPDX-License-Identifier: GPL-3.0-or-later
#include "Database.h"

#include <QDateTime>
#include <QFile>
#include <QTimeZone>
#include <QVariantMap>
#include <sqlite3.h>

namespace {

// Desktop v1 schema (src/core/Migrations.cpp in the desktop tree), verbatim.
constexpr const char *kSchemaSql =
    "CREATE TABLE IF NOT EXISTS moods ("
    " id INTEGER PRIMARY KEY, mood_key TEXT NOT NULL,"
    " valence INTEGER NOT NULL CHECK (valence BETWEEN -2 AND 2),"
    " reflection TEXT, note TEXT, created_at INTEGER NOT NULL,"
    " tz_offset_min INTEGER NOT NULL);"
    "CREATE INDEX IF NOT EXISTS idx_moods_created ON moods(created_at DESC);"
    "CREATE INDEX IF NOT EXISTS idx_moods_key_created ON moods(mood_key, created_at DESC);"
    "CREATE TABLE IF NOT EXISTS tasks ("
    " id INTEGER PRIMARY KEY, title TEXT NOT NULL, notes TEXT, due_date TEXT,"
    " priority INTEGER NOT NULL DEFAULT 1 CHECK (priority IN (0,1,2)),"
    " tags TEXT NOT NULL DEFAULT '',"
    " is_completed INTEGER NOT NULL DEFAULT 0, sort_order INTEGER NOT NULL,"
    " created_at INTEGER NOT NULL, updated_at INTEGER NOT NULL, completed_at INTEGER);"
    "CREATE INDEX IF NOT EXISTS idx_tasks_status_due ON tasks(is_completed, due_date);"
    "CREATE INDEX IF NOT EXISTS idx_tasks_status_sort ON tasks(is_completed, sort_order);"
    "CREATE TABLE IF NOT EXISTS gratitude_entries ("
    " id INTEGER PRIMARY KEY, prompt TEXT NOT NULL, response TEXT NOT NULL,"
    " reflection TEXT, duration_sec INTEGER NOT NULL DEFAULT 0,"
    " created_at INTEGER NOT NULL, tz_offset_min INTEGER NOT NULL);"
    "CREATE INDEX IF NOT EXISTS idx_gratitude_created ON gratitude_entries(created_at DESC);"
    "CREATE TABLE IF NOT EXISTS feedback ("
    " id INTEGER PRIMARY KEY, type TEXT NOT NULL,"
    " rating INTEGER NOT NULL CHECK (rating BETWEEN 1 AND 5),"
    " message TEXT, created_at INTEGER NOT NULL);"
    "CREATE TABLE IF NOT EXISTS cached_content ("
    " identifier TEXT PRIMARY KEY, title TEXT NOT NULL, description TEXT,"
    " media_type TEXT NOT NULL CHECK (media_type IN ('texts','audio','movies')),"
    " category TEXT, media_url TEXT, runtime_sec INTEGER, license_url TEXT,"
    " is_favorite INTEGER NOT NULL DEFAULT 0, cached_at INTEGER NOT NULL,"
    " expires_at INTEGER);"
    "CREATE INDEX IF NOT EXISTS idx_cached_content_fav_time"
    " ON cached_content(is_favorite DESC, cached_at DESC);"
    "CREATE INDEX IF NOT EXISTS idx_cached_content_media_type"
    " ON cached_content(media_type, is_favorite DESC, cached_at DESC);"
    "CREATE INDEX IF NOT EXISTS idx_cached_content_expires"
    " ON cached_content(expires_at) WHERE is_favorite = 0 AND expires_at IS NOT NULL;"
    "CREATE TABLE IF NOT EXISTS content_history ("
    " id INTEGER PRIMARY KEY,"
    " source TEXT NOT NULL DEFAULT 'ia' CHECK (source IN ('ia')),"
    " content_ref TEXT NOT NULL, viewed_at INTEGER NOT NULL);"
    "CREATE INDEX IF NOT EXISTS idx_history_source_viewed"
    " ON content_history(source, viewed_at DESC);"
    "CREATE TABLE IF NOT EXISTS game_stats ("
    " game_id TEXT NOT NULL, variant TEXT NOT NULL DEFAULT '',"
    " high_score INTEGER NOT NULL DEFAULT 0, best_time_ms INTEGER,"
    " wins INTEGER NOT NULL DEFAULT 0, losses INTEGER NOT NULL DEFAULT 0,"
    " draws INTEGER NOT NULL DEFAULT 0, progress_json TEXT,"
    " updated_at INTEGER NOT NULL, PRIMARY KEY (game_id, variant));"
    "CREATE TABLE IF NOT EXISTS achievements ("
    " achievement_id TEXT PRIMARY KEY, unlocked_at INTEGER NOT NULL);"
    "CREATE TABLE IF NOT EXISTS ai_conversations ("
    " id INTEGER PRIMARY KEY, title TEXT NOT NULL,"
    " created_at INTEGER NOT NULL, updated_at INTEGER NOT NULL);"
    "CREATE INDEX IF NOT EXISTS idx_ai_conv_updated"
    " ON ai_conversations(updated_at DESC);"
    "CREATE TABLE IF NOT EXISTS ai_messages ("
    " id INTEGER PRIMARY KEY,"
    " conversation_id INTEGER NOT NULL REFERENCES ai_conversations(id) ON DELETE CASCADE,"
    " role TEXT NOT NULL CHECK (role IN ('user','assistant')),"
    " content TEXT NOT NULL, created_at INTEGER NOT NULL);"
    "CREATE INDEX IF NOT EXISTS idx_ai_messages_conv"
    " ON ai_messages(conversation_id, created_at);"
    "CREATE TABLE IF NOT EXISTS app_settings ("
    " key TEXT PRIMARY KEY, value TEXT NOT NULL);"
    // Android-local companion chat log (desktop uses ai_conversations/
    // ai_messages; this extra table is ignored by desktop and ensured
    // on open so a desktop-created vault also works here).
    "CREATE TABLE IF NOT EXISTS companion_messages ("
    " id INTEGER PRIMARY KEY, role TEXT NOT NULL, content TEXT NOT NULL,"
    " created_at INTEGER NOT NULL);";

bool execMulti(sqlite3 *db, const char *sql, QString *err) {
    const QStringList statements = QString::fromLatin1(sql).split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (const QString &stmt : statements) {
        const QString trimmed = stmt.trimmed();
        if (trimmed.isEmpty()) {
            continue;
        }
        char *errMsg = nullptr;
        const int rc = sqlite3_exec(db, trimmed.toUtf8().constData(), nullptr, nullptr, &errMsg);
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
    }
    return true;
}

bool execOne(sqlite3 *db, const QString &sql, QString *err) {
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

struct Stmt {
    sqlite3_stmt *s = nullptr;
    explicit Stmt(sqlite3 *db, const char *sql) { sqlite3_prepare_v2(db, sql, -1, &s, nullptr); }
    ~Stmt() {
        if (s) {
            sqlite3_finalize(s);
        }
    }
    bool ok() const { return s != nullptr; }
    bool stepRow() const { return s && sqlite3_step(s) == SQLITE_ROW; }
};

void bindVariant(sqlite3_stmt *stmt, int idx, const QVariant &v) {
    if (!v.isValid() || v.isNull()) {
        sqlite3_bind_null(stmt, idx);
        return;
    }
    switch (v.typeId()) {
    case QMetaType::Bool:
        sqlite3_bind_int64(stmt, idx, v.toBool() ? 1 : 0);
        break;
    case QMetaType::Int:
    case QMetaType::LongLong:
    case QMetaType::UInt:
    case QMetaType::ULongLong:
        sqlite3_bind_int64(stmt, idx, v.toLongLong());
        break;
    case QMetaType::Double:
        sqlite3_bind_double(stmt, idx, v.toDouble());
        break;
    case QMetaType::QByteArray: {
        const QByteArray b = v.toByteArray();
        sqlite3_bind_blob(stmt, idx, b.constData(), b.size(), SQLITE_TRANSIENT);
        break;
    }
    default: {
        const QByteArray b = v.toString().toUtf8();
        sqlite3_bind_text(stmt, idx, b.constData(), b.size(), SQLITE_TRANSIENT);
        break;
    }
    }
}

QVariant columnVariant(sqlite3_stmt *stmt, int col) {
    const int type = sqlite3_column_type(stmt, col);
    switch (type) {
    case SQLITE_INTEGER:
        return QVariant::fromValue<qint64>(sqlite3_column_int64(stmt, col));
    case SQLITE_FLOAT:
        return QVariant::fromValue<double>(sqlite3_column_double(stmt, col));
    case SQLITE_TEXT:
        return QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(stmt, col)),
                                 sqlite3_column_bytes(stmt, col));
    case SQLITE_BLOB:
        return QByteArray(static_cast<const char *>(sqlite3_column_blob(stmt, col)),
                          sqlite3_column_bytes(stmt, col));
    default:
        return QVariant();
    }
}

QVariantList fetchMaps(sqlite3 *db, const char *sql) {
    QVariantList rows;
    Stmt st(db, sql);
    if (!st.ok()) {
        return rows;
    }
    const int cols = sqlite3_column_count(st.s);
    while (st.stepRow()) {
        QVariantMap map;
        for (int i = 0; i < cols; ++i) {
            map.insert(QString::fromUtf8(sqlite3_column_name(st.s, i)), columnVariant(st.s, i));
        }
        rows.append(map);
    }
    return rows;
}

QDateTime toLocal(qint64 utcMs, int tzOffsetMin) {
    return QDateTime::fromMSecsSinceEpoch(utcMs, QTimeZone::fromSecondsAheadOfUtc(tzOffsetMin * 60));
}

QString keyPragma(const QByteArray &rawKey32, bool rekey) {
    // True raw-key form: x'<64 hex>' (closing quote included). Without
    // it SQLCipher falls back to passphrase PBKDF2 of the hex text.
    return QStringLiteral("PRAGMA %1 = \"x'%2'\";")
        .arg(rekey ? QStringLiteral("rekey") : QStringLiteral("key"),
             QString::fromLatin1(rawKey32.toHex()));
}

// Legacy form used by older Android builds (missing closing quote, so
// SQLCipher derived the key via PBKDF2 from the hex text). Kept only to
// detect and convert pre-fix vaults on open; see openVaultFile.
QString legacyKeyPragma(const QByteArray &rawKey32) {
    return QStringLiteral("PRAGMA key = \"x'%1\";").arg(QString::fromLatin1(rawKey32.toHex()));
}

} // namespace

Database::Database() = default;

Database::~Database() { close(); }

void Database::close() {
    if (m_db) {
        sqlite3_close(m_db);
        m_db = nullptr;
    }
    m_filePath.clear();
}

bool Database::isEncryptedOnDisk(const QString &path) {
    QFile file(path);
    if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
        return false;
    }
    return !file.read(16).startsWith("SQLite format 3");
}

int Database::readUserVersion(sqlite3 *db) {
    Stmt st(db, "PRAGMA user_version;");
    if (st.ok() && st.stepRow()) {
        return sqlite3_column_int(st.s, 0);
    }
    return -1;
}

bool Database::applySchemaIfNeeded(sqlite3 *db, QString *errorOut) {
    if (!db) {
        if (errorOut) {
            *errorOut = QStringLiteral("Database is not open.");
        }
        return false;
    }
    const int version = readUserVersion(db);
    if (version > 1) {
        if (errorOut) {
            *errorOut = QStringLiteral("Database schema version (%1) is newer than this application supports (1).").arg(version);
        }
        return false;
    }
    if (version >= 1) {
        // Ensure the Android-local companion table exists even in a
        // desktop-created v1 vault (which has ai_* tables instead).
        return execOne(db, QStringLiteral(
                           "CREATE TABLE IF NOT EXISTS companion_messages ("
                           " id INTEGER PRIMARY KEY, role TEXT NOT NULL, content TEXT NOT NULL,"
                           " created_at INTEGER NOT NULL);"),
                       errorOut);
    }
    QString err;
    if (!execOne(db, QStringLiteral("BEGIN;"), &err) || !execMulti(db, kSchemaSql, &err)
        || !execOne(db, QStringLiteral("PRAGMA user_version = 1;"), &err)) {
        execOne(db, QStringLiteral("ROLLBACK;"), nullptr);
        if (errorOut) {
            *errorOut = err;
        }
        return false;
    }
    if (!execOne(db, QStringLiteral("COMMIT;"), &err)) {
        if (errorOut) {
            *errorOut = err;
        }
        return false;
    }
    return true;
}

// Ported from desktop Database::openEncrypted / verifySqlCipherLinked.
namespace {

QString cipherVersionString() {
    sqlite3 *probeDb = nullptr;
    if (sqlite3_open_v2(":memory:", &probeDb,
                        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
        if (probeDb) {
            sqlite3_close(probeDb);
        }
        return {};
    }
    QString ver;
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(probeDb, "PRAGMA cipher_version;", -1, &stmt, nullptr) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            const unsigned char *text = sqlite3_column_text(stmt, 0);
            if (text) {
                ver = QString::fromUtf8(reinterpret_cast<const char *>(text)).trimmed();
            }
        }
    }
    if (stmt) {
        sqlite3_finalize(stmt);
    }
    sqlite3_close(probeDb);
    return ver;
}

bool verifySqlCipherLinked() {
    sqlite3 *probeDb = nullptr;
    if (sqlite3_open_v2(":memory:", &probeDb,
                        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
        if (probeDb) {
            sqlite3_close(probeDb);
        }
        return false;
    }
    sqlite3_stmt *stmt = nullptr;
    bool ok = false;
    if (sqlite3_prepare_v2(probeDb, "PRAGMA cipher_version;", -1, &stmt, nullptr) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            const unsigned char *ver = sqlite3_column_text(stmt, 0);
            ok = ver != nullptr && ver[0] != '\0';
        }
    }
    if (stmt) {
        sqlite3_finalize(stmt);
    }
    sqlite3_close(probeDb);
    return ok;
}

} // namespace

QString Database::sqlCipherVersion() {
    return cipherVersionString();
}

bool Database::openVaultFile(const QString &path, const QByteArray &rawKey32, QString *errorOut) {
    close();
    if (rawKey32.size() != 32) {
        if (errorOut) {
            *errorOut = QStringLiteral("Invalid raw encryption key length.");
        }
        return false;
    }
    if (!verifySqlCipherLinked()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Fatal error: SQLCipher engine is not linked.");
        }
        return false;
    }
    // One open attempt: key pragma, security pragmas (desktop order),
    // then probe sqlite_master (prepare AND step must yield a row; a
    // wrong key surfaces as SQLITE_NOTADB, "file is not a database").
    // Returns 0 on success (outDb set), 1 on probe failure, -1 on hard
    // failure (outErr set, handle closed).
    auto tryOpen = [&](const QString &keySql, sqlite3 *&outDb, QString &outErr) -> int {
        outDb = nullptr;
        sqlite3 *db = nullptr;
        if (sqlite3_open_v2(path.toUtf8().constData(), &db,
                            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
            outErr = db ? QString::fromUtf8(sqlite3_errmsg(db))
                        : QStringLiteral("Could not open vault database.");
            if (db) {
                sqlite3_close(db);
            }
            return -1;
        }
        if (!execOne(db, keySql, &outErr)) {
            sqlite3_close(db);
            outErr = QStringLiteral("Failed to apply SQLCipher raw encryption key.");
            return -1;
        }
        if (!execOne(db, QStringLiteral("PRAGMA cipher_memory_security = ON;"), &outErr)
            || !execOne(db, QStringLiteral("PRAGMA secure_delete = ON;"), &outErr)
            || !execOne(db, QStringLiteral("PRAGMA temp_store = MEMORY;"), &outErr)) {
            sqlite3_close(db);
            return -1;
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
            sqlite3_close(db);
            return 1;
        }
        outDb = db;
        return 0;
    };

    sqlite3 *db = nullptr;
    QString err;
    const int attempt = tryOpen(keyPragma(rawKey32, false), db, err);
    if (attempt < 0) {
        if (errorOut) {
            *errorOut = err;
        }
        return false;
    }
    if (attempt == 1) {
        // Not a true raw-key file. Older Android builds encrypted vaults
        // with the legacy pragma above (PBKDF2 of the hex text), which
        // desktop-class raw-key readers cannot open. Retry with that
        // form; if it opens, rekey in place to the true raw-key format
        // (same key bytes) so the file becomes desktop-compatible. If
        // the rekey fails, this session still works via the legacy
        // handle and conversion retries on the next open.
        const int legacy = tryOpen(legacyKeyPragma(rawKey32), db, err);
        if (legacy < 0) {
            if (errorOut) {
                *errorOut = err;
            }
            return false;
        }
        if (legacy == 1) {
            if (errorOut) {
                *errorOut = QStringLiteral("Incorrect passphrase");
            }
            return false;
        }
        QString rekeyErr;
        execOne(db, keyPragma(rawKey32, true), &rekeyErr);
    }

    execOne(db, QStringLiteral("PRAGMA journal_mode = DELETE;"), nullptr);
    execOne(db, QStringLiteral("PRAGMA synchronous = NORMAL;"), nullptr);
    execOne(db, QStringLiteral("PRAGMA cache_size = -8000;"), nullptr);
    execOne(db, QStringLiteral("PRAGMA mmap_size = 0;"), nullptr);
    execOne(db, QStringLiteral("PRAGMA foreign_keys = ON;"), nullptr);
    m_db = db;
    m_filePath = path;
    return true;
}

bool Database::rekey(const QByteArray &newRawKey32, QString *errorOut) {
    if (!m_db || newRawKey32.size() != 32) {
        if (errorOut) {
            *errorOut = QStringLiteral("Database is not open or key is invalid.");
        }
        return false;
    }
    return execOne(m_db, keyPragma(newRawKey32, true), errorOut);
}

// ---- Moods ---------------------------------------------------------------

QVariantList Database::fetchMoods() const {
    if (!m_db) {
        return {};
    }
    QVariantList rows = fetchMaps(m_db,
        "SELECT id, mood_key AS moodKey, valence, reflection, note,"
        " created_at AS createdAt, tz_offset_min AS tzOffsetMin"
        " FROM moods ORDER BY created_at DESC, id DESC");
    for (QVariant &v : rows) {
        QVariantMap m = v.toMap();
        const QDateTime local = toLocal(m.value(QStringLiteral("createdAt")).toLongLong(),
                                        m.value(QStringLiteral("tzOffsetMin")).toInt());
        m.insert(QStringLiteral("dateLabel"), local.toString(QStringLiteral("dd MMM yyyy")));
        m.insert(QStringLiteral("timeLabel"), local.toString(QStringLiteral("hh:mm")));
        m.insert(QStringLiteral("isoDate"), local.date().toString(Qt::ISODate));
        v = m;
    }
    return rows;
}

bool Database::insertMood(const QString &moodKey, int valence, const QString &note,
                          qint64 createdAtMs, int tzOffsetMin) {
    if (!m_db) {
        return false;
    }
    Stmt st(m_db, "INSERT INTO moods (mood_key, valence, reflection, note, created_at, tz_offset_min) VALUES (?, ?, '', ?, ?, ?)");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, moodKey);
    bindVariant(st.s, 2, valence);
    bindVariant(st.s, 3, note);
    bindVariant(st.s, 4, createdAtMs);
    bindVariant(st.s, 5, tzOffsetMin);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

bool Database::updateMood(qint64 id, const QString &moodKey, int valence, const QString &note) {
    if (!m_db) {
        return false;
    }
    // Desktop MoodRepository::update: mood/note only, reflection untouched.
    Stmt st(m_db, "UPDATE moods SET mood_key = ?, valence = ?, note = ? WHERE id = ?");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, moodKey);
    bindVariant(st.s, 2, valence);
    bindVariant(st.s, 3, note);
    bindVariant(st.s, 4, id);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

bool Database::setMoodReflection(qint64 id, const QString &reflection) {
    if (!m_db) {
        return false;
    }
    // Desktop MoodRepository::saveReflection.
    Stmt st(m_db, "UPDATE moods SET reflection = ? WHERE id = ?");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, reflection);
    bindVariant(st.s, 2, id);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

qint64 Database::lastInsertRowid() const {
    if (!m_db) {
        return 0;
    }
    return static_cast<qint64>(sqlite3_last_insert_rowid(m_db));
}

bool Database::deleteMood(qint64 id) {
    if (!m_db) {
        return false;
    }
    Stmt st(m_db, "DELETE FROM moods WHERE id = ?");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, id);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

// ---- Tasks ---------------------------------------------------------------

QVariantList Database::fetchTasks() const {
    if (!m_db) {
        return {};
    }
    // Desktop fetchAll order (manual base order; UI sorts/filters).
    QVariantList rows = fetchMaps(m_db,
        "SELECT id, title, notes, due_date AS dueDate, priority, tags,"
        " is_completed AS isCompletedRaw, sort_order AS sortOrder,"
        " created_at AS createdAt, updated_at AS updatedAt, completed_at AS completedAt"
        " FROM tasks ORDER BY sort_order ASC, id ASC");
    for (QVariant &v : rows) {
        QVariantMap m = v.toMap();
        m.insert(QStringLiteral("isCompleted"), m.value(QStringLiteral("isCompletedRaw")).toInt() != 0);
        m.remove(QStringLiteral("isCompletedRaw"));
        v = m;
    }
    return rows;
}

bool Database::insertTask(const QString &title, int priority, const QString &dueDateIso,
                          qint64 createdAtMs, qint64 updatedAtMs) {
    if (!m_db) {
        return false;
    }
    Stmt st(m_db,
        "INSERT INTO tasks (title, notes, due_date, priority, tags, is_completed,"
        " sort_order, created_at, updated_at, completed_at)"
        " VALUES (?, '', ?, ?, '', 0,"
        " (SELECT COALESCE(MAX(sort_order), -1) + 1 FROM tasks), ?, ?, NULL)");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, title);
    bindVariant(st.s, 2, dueDateIso.isEmpty() ? QVariant() : QVariant(dueDateIso));
    bindVariant(st.s, 3, priority);
    bindVariant(st.s, 4, createdAtMs);
    bindVariant(st.s, 5, updatedAtMs);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

bool Database::insertTaskFull(const QString &title, const QString &notes, const QString &dueDateIso,
                              int priority, const QString &tags, bool completed,
                              qint64 createdAtMs, qint64 updatedAtMs, qint64 completedAtMs) {
    if (!m_db) {
        return false;
    }
    // Desktop TaskRepository::insert: sort_order appended as max + 1.
    Stmt st(m_db,
        "INSERT INTO tasks (title, notes, due_date, priority, tags, is_completed,"
        " sort_order, created_at, updated_at, completed_at)"
        " VALUES (?, ?, ?, ?, ?, ?,"
        " (SELECT COALESCE(MAX(sort_order), -1) + 1 FROM tasks), ?, ?, ?)");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, title);
    bindVariant(st.s, 2, notes);
    bindVariant(st.s, 3, dueDateIso.isEmpty() ? QVariant() : QVariant(dueDateIso));
    bindVariant(st.s, 4, priority);
    bindVariant(st.s, 5, tags);
    bindVariant(st.s, 6, completed ? 1 : 0);
    bindVariant(st.s, 7, createdAtMs);
    bindVariant(st.s, 8, updatedAtMs);
    bindVariant(st.s, 9, completed ? QVariant::fromValue(completedAtMs) : QVariant());
    return sqlite3_step(st.s) == SQLITE_DONE;
}

bool Database::updateTask(qint64 id, const QString &title, const QString &notes, const QString &dueDateIso,
                          int priority, const QString &tags, bool completed, qint64 updatedAtMs) {
    if (!m_db) {
        return false;
    }
    // Desktop TaskRepository::update: completed_at is set when a task is
    // newly completed, preserved when it stays completed, cleared when
    // uncompleted (COALESCE keeps the stored value in the middle case).
    Stmt st(m_db,
        "UPDATE tasks SET title = ?, notes = ?, due_date = ?, priority = ?, tags = ?,"
        " is_completed = ?, updated_at = ?,"
        " completed_at = CASE WHEN ? THEN COALESCE(completed_at, ?) ELSE NULL END"
        " WHERE id = ?");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, title);
    bindVariant(st.s, 2, notes);
    bindVariant(st.s, 3, dueDateIso.isEmpty() ? QVariant() : QVariant(dueDateIso));
    bindVariant(st.s, 4, priority);
    bindVariant(st.s, 5, tags);
    bindVariant(st.s, 6, completed ? 1 : 0);
    bindVariant(st.s, 7, updatedAtMs);
    bindVariant(st.s, 8, completed ? 1 : 0);
    bindVariant(st.s, 9, updatedAtMs);
    bindVariant(st.s, 10, id);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

bool Database::reorderTasks(const QVariantList &orderedIds) {
    if (!m_db) {
        return false;
    }
    // Desktop TaskRepository::updateSortOrders: single transaction,
    // sort_order = index in the ordered id list.
    if (!execOne(m_db, QStringLiteral("BEGIN;"), nullptr)) {
        return false;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    Stmt st(m_db, "UPDATE tasks SET sort_order = ?, updated_at = ? WHERE id = ?");
    if (!st.ok()) {
        execOne(m_db, QStringLiteral("ROLLBACK;"), nullptr);
        return false;
    }
    for (int i = 0; i < orderedIds.size(); ++i) {
        sqlite3_reset(st.s);
        bindVariant(st.s, 1, i);
        bindVariant(st.s, 2, now);
        bindVariant(st.s, 3, orderedIds.at(i));
        if (sqlite3_step(st.s) != SQLITE_DONE) {
            execOne(m_db, QStringLiteral("ROLLBACK;"), nullptr);
            return false;
        }
    }
    return execOne(m_db, QStringLiteral("COMMIT;"), nullptr);
}

bool Database::setTaskCompleted(qint64 id, bool completed, qint64 completedAtMs) {
    if (!m_db) {
        return false;
    }
    Stmt st(m_db, "UPDATE tasks SET is_completed = ?, completed_at = ?, updated_at = ? WHERE id = ?");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, completed ? 1 : 0);
    bindVariant(st.s, 2, completed ? QVariant::fromValue(completedAtMs) : QVariant());
    bindVariant(st.s, 3, completedAtMs);
    bindVariant(st.s, 4, id);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

bool Database::deleteTask(qint64 id) {
    if (!m_db) {
        return false;
    }
    Stmt st(m_db, "DELETE FROM tasks WHERE id = ?");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, id);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

// ---- Gratitude -----------------------------------------------------------

QVariantList Database::fetchGratitude() const {
    if (!m_db) {
        return {};
    }
    QVariantList rows = fetchMaps(m_db,
        "SELECT id, prompt, response, reflection,"
        " created_at AS createdAt, tz_offset_min AS tzOffsetMin"
        " FROM gratitude_entries ORDER BY created_at DESC, id DESC LIMIT 100");
    for (QVariant &v : rows) {
        QVariantMap m = v.toMap();
        const QDateTime local = toLocal(m.value(QStringLiteral("createdAt")).toLongLong(),
                                        m.value(QStringLiteral("tzOffsetMin")).toInt());
        m.insert(QStringLiteral("dateLabel"), local.toString(QStringLiteral("dd MMM yyyy")));
        v = m;
    }
    return rows;
}

bool Database::insertGratitude(const QString &prompt, const QString &response,
                               qint64 createdAtMs, int tzOffsetMin) {
    if (!m_db) {
        return false;
    }
    Stmt st(m_db,
        "INSERT INTO gratitude_entries (prompt, response, reflection, duration_sec,"
        " created_at, tz_offset_min) VALUES (?, ?, '', 0, ?, ?)");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, prompt);
    bindVariant(st.s, 2, response);
    bindVariant(st.s, 3, createdAtMs);
    bindVariant(st.s, 4, tzOffsetMin);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

bool Database::setGratitudeReflection(qint64 id, const QString &reflection) {
    if (!m_db) {
        return false;
    }
    Stmt st(m_db, "UPDATE gratitude_entries SET reflection = ? WHERE id = ?");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, reflection);
    bindVariant(st.s, 2, id);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

// ---- Companion chat ------------------------------------------------------

QVariantList Database::fetchChat(int limit) const {
    if (!m_db) {
        return {};
    }
    Stmt st(m_db,
        "SELECT id, role, content, created_at AS createdAt FROM companion_messages"
        " ORDER BY id DESC LIMIT ?");
    if (!st.ok()) {
        return {};
    }
    bindVariant(st.s, 1, limit);
    QVariantList rows;
    const int cols = sqlite3_column_count(st.s);
    while (st.stepRow()) {
        QVariantMap map;
        for (int i = 0; i < cols; ++i) {
            map.insert(QString::fromUtf8(sqlite3_column_name(st.s, i)), columnVariant(st.s, i));
        }
        rows.append(map);
    }
    QVariantList chronological;
    for (int i = rows.size() - 1; i >= 0; --i) {
        chronological.append(rows.at(i));
    }
    return chronological;
}

bool Database::insertChat(const QString &role, const QString &content, qint64 createdAtMs) {
    if (!m_db) {
        return false;
    }
    Stmt st(m_db, "INSERT INTO companion_messages (role, content, created_at) VALUES (?, ?, ?)");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, role);
    bindVariant(st.s, 2, content);
    bindVariant(st.s, 3, createdAtMs);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

bool Database::clearChat() {
    if (!m_db) {
        return false;
    }
    return execOne(m_db, QStringLiteral("DELETE FROM companion_messages;"), nullptr);
}

// ---- Settings ------------------------------------------------------------

QString Database::setting(const QString &key, const QString &fallback) const {
    if (!m_db) {
        return fallback;
    }
    Stmt st(m_db, "SELECT value FROM app_settings WHERE key = ?");
    if (!st.ok()) {
        return fallback;
    }
    bindVariant(st.s, 1, key);
    if (st.stepRow()) {
        return sqlite3_column_text(st.s, 0)
                   ? QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(st.s, 0)))
                   : QString();
    }
    return fallback;
}

bool Database::setSetting(const QString &key, const QString &value) {
    if (!m_db) {
        return false;
    }
    Stmt st(m_db,
        "INSERT INTO app_settings (key, value) VALUES (?, ?)"
        " ON CONFLICT(key) DO UPDATE SET value = excluded.value");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, key);
    bindVariant(st.s, 2, value);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

bool Database::removeSetting(const QString &key) {
    if (!m_db) {
        return false;
    }
    Stmt st(m_db, "DELETE FROM app_settings WHERE key = ?");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, key);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

// ---- Game stats ------------------------------------------------------------

QVariantMap Database::gameStat(const QString &gameId, const QString &variant) const {
    QVariantMap rec{
        {QStringLiteral("gameId"), gameId},
        {QStringLiteral("variant"), variant},
        {QStringLiteral("highScore"), 0},
        {QStringLiteral("bestTimeMs"), 0},
        {QStringLiteral("hasBestTime"), false},
        {QStringLiteral("wins"), 0},
        {QStringLiteral("losses"), 0},
        {QStringLiteral("draws"), 0},
        {QStringLiteral("updatedAt"), 0},
    };
    if (!m_db || gameId.isEmpty()) {
        return rec;
    }
    Stmt st(m_db,
            "SELECT high_score, best_time_ms, wins, losses, draws, updated_at"
            " FROM game_stats WHERE game_id = ? AND variant = ?");
    if (!st.ok()) {
        return rec;
    }
    bindVariant(st.s, 1, gameId);
    bindVariant(st.s, 2, variant);
    if (st.stepRow()) {
        rec.insert(QStringLiteral("highScore"), sqlite3_column_int(st.s, 0));
        if (sqlite3_column_type(st.s, 1) != SQLITE_NULL) {
            rec.insert(QStringLiteral("bestTimeMs"), sqlite3_column_int64(st.s, 1));
            rec.insert(QStringLiteral("hasBestTime"), true);
        }
        rec.insert(QStringLiteral("wins"), sqlite3_column_int(st.s, 2));
        rec.insert(QStringLiteral("losses"), sqlite3_column_int(st.s, 3));
        rec.insert(QStringLiteral("draws"), sqlite3_column_int(st.s, 4));
        rec.insert(QStringLiteral("updatedAt"), sqlite3_column_int64(st.s, 5));
    }
    return rec;
}

bool Database::recordGameScore(const QString &gameId, int score, const QString &variant) {
    if (!m_db || gameId.isEmpty()) {
        return false;
    }
    Stmt st(m_db,
            "INSERT INTO game_stats (game_id, variant, high_score, best_time_ms, wins, losses, draws,"
            " progress_json, updated_at) VALUES (?, ?, ?, NULL, 0, 0, 0, '', ?)"
            " ON CONFLICT(game_id, variant) DO UPDATE SET"
            " high_score = MAX(game_stats.high_score, excluded.high_score),"
            " updated_at = excluded.updated_at");
    if (!st.ok()) {
        return false;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bindVariant(st.s, 1, gameId);
    bindVariant(st.s, 2, variant);
    bindVariant(st.s, 3, score);
    bindVariant(st.s, 4, now);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

bool Database::recordGameTime(const QString &gameId, qint64 elapsedMs, const QString &variant) {
    if (!m_db || gameId.isEmpty() || elapsedMs < 0) {
        return false;
    }
    Stmt st(m_db,
            "INSERT INTO game_stats (game_id, variant, high_score, best_time_ms, wins, losses, draws,"
            " progress_json, updated_at) VALUES (?, ?, 0, ?, 0, 0, 0, '', ?)"
            " ON CONFLICT(game_id, variant) DO UPDATE SET"
            " best_time_ms = CASE WHEN game_stats.best_time_ms IS NULL"
            "   OR excluded.best_time_ms < game_stats.best_time_ms"
            "   THEN excluded.best_time_ms ELSE game_stats.best_time_ms END,"
            " updated_at = excluded.updated_at");
    if (!st.ok()) {
        return false;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bindVariant(st.s, 1, gameId);
    bindVariant(st.s, 2, variant);
    bindVariant(st.s, 3, elapsedMs);
    bindVariant(st.s, 4, now);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

bool Database::recordGameOutcome(const QString &gameId, int outcome, const QString &variant) {
    if (!m_db || gameId.isEmpty()) {
        return false;
    }
    Stmt st(m_db,
            "INSERT INTO game_stats (game_id, variant, high_score, best_time_ms, wins, losses, draws,"
            " progress_json, updated_at) VALUES (?, ?, 0, NULL, ?, ?, ?, '', ?)"
            " ON CONFLICT(game_id, variant) DO UPDATE SET"
            " wins = game_stats.wins + excluded.wins,"
            " losses = game_stats.losses + excluded.losses,"
            " draws = game_stats.draws + excluded.draws,"
            " updated_at = excluded.updated_at");
    if (!st.ok()) {
        return false;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bindVariant(st.s, 1, gameId);
    bindVariant(st.s, 2, variant);
    bindVariant(st.s, 3, outcome > 0 ? 1 : 0);
    bindVariant(st.s, 4, outcome < 0 ? 1 : 0);
    bindVariant(st.s, 5, outcome == 0 ? 1 : 0);
    bindVariant(st.s, 6, now);
    return sqlite3_step(st.s) == SQLITE_DONE;
}

// ---- Achievements ----------------------------------------------------------

QVariantList Database::fetchAchievements() const {
    if (!m_db) {
        return {};
    }
    return fetchMaps(m_db,
                     "SELECT achievement_id AS achievementId, unlocked_at AS unlockedAt"
                     " FROM achievements ORDER BY unlocked_at DESC, achievement_id ASC");
}

bool Database::unlockAchievement(const QString &achievementId, qint64 unlockedAtMs) {
    if (!m_db || achievementId.isEmpty()) {
        return false;
    }
    Stmt st(m_db, "INSERT OR IGNORE INTO achievements (achievement_id, unlocked_at) VALUES (?, ?)");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, achievementId);
    bindVariant(st.s, 2, unlockedAtMs);
    if (sqlite3_step(st.s) != SQLITE_DONE) {
        return false;
    }
    return sqlite3_changes64(m_db) > 0;
}

bool Database::isAchievementUnlocked(const QString &achievementId) const {
    if (!m_db || achievementId.isEmpty()) {
        return false;
    }
    Stmt st(m_db, "SELECT 1 FROM achievements WHERE achievement_id = ? LIMIT 1");
    if (!st.ok()) {
        return false;
    }
    bindVariant(st.s, 1, achievementId);
    return st.stepRow();
}

bool Database::clearAllData() {
    if (!m_db) {
        return false;
    }
    const QStringList statements = {
        QStringLiteral("DELETE FROM moods;"),
        QStringLiteral("DELETE FROM tasks;"),
        QStringLiteral("DELETE FROM gratitude_entries;"),
        QStringLiteral("DELETE FROM companion_messages;"),
        QStringLiteral("DELETE FROM app_settings;"),
        QStringLiteral("DELETE FROM game_stats;"),
        QStringLiteral("DELETE FROM achievements;"),
    };
    if (!execOne(m_db, QStringLiteral("BEGIN;"), nullptr)) {
        return false;
    }
    for (const QString &s : statements) {
        if (!execOne(m_db, s, nullptr)) {
            execOne(m_db, QStringLiteral("ROLLBACK;"), nullptr);
            return false;
        }
    }
    return execOne(m_db, QStringLiteral("COMMIT;"), nullptr);
}

bool Database::importPlainRowsFrom(const QString &plainPath, QString *errorOut) {
    if (!m_db) {
        if (errorOut) {
            *errorOut = QStringLiteral("Vault database is not open.");
        }
        return false;
    }
    sqlite3 *plain = nullptr;
    if (sqlite3_open_v2(plainPath.toUtf8().constData(), &plain, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        if (errorOut) {
            *errorOut = QStringLiteral("Could not open the plain database to import.");
        }
        if (plain) {
            sqlite3_close(plain);
        }
        return false;
    }
    auto hasTable = [&plain](const char *name) {
        Stmt st(plain, "SELECT count(*) FROM sqlite_master WHERE type='table' AND name=?");
        if (!st.ok()) {
            return false;
        }
        bindVariant(st.s, 1, QString::fromLatin1(name));
        return st.stepRow() && sqlite3_column_int(st.s, 0) > 0;
    };
    if (!hasTable("moods")) {
        if (errorOut) {
            *errorOut = QStringLiteral("Source database has no mood table. Nothing was changed.");
        }
        sqlite3_close(plain);
        return false;
    }

    const QVariantList moodRows = fetchMaps(plain, "SELECT * FROM moods ORDER BY id");
    const QVariantList taskRows = hasTable("tasks") ? fetchMaps(plain, "SELECT * FROM tasks ORDER BY id") : QVariantList{};
    const QVariantList gratitudeRows = hasTable("gratitude_entries")
        ? fetchMaps(plain, "SELECT * FROM gratitude_entries ORDER BY id")
        : QVariantList{};
    const QVariantList settingRows = hasTable("app_settings")
        ? fetchMaps(plain, "SELECT key, value FROM app_settings")
        : QVariantList{};
    const QVariantList gameStatRows = hasTable("game_stats")
        ? fetchMaps(plain, "SELECT * FROM game_stats ORDER BY game_id, variant")
        : QVariantList{};
    const QVariantList achievementRows = hasTable("achievements")
        ? fetchMaps(plain, "SELECT * FROM achievements ORDER BY unlocked_at, achievement_id")
        : QVariantList{};
    QVariantList chatRows;
    if (hasTable("companion_messages")) {
        chatRows = fetchMaps(plain, "SELECT role, content, created_at FROM companion_messages ORDER BY id");
    } else if (hasTable("ai_messages")) {
        qint64 convId = -1;
        {
            Stmt st(plain, "SELECT conversation_id FROM ai_messages ORDER BY created_at DESC, id DESC LIMIT 1");
            if (st.ok() && st.stepRow()) {
                convId = sqlite3_column_int64(st.s, 0);
            }
        }
        if (convId >= 0) {
            Stmt st(plain,
                "SELECT role, content, created_at FROM ai_messages WHERE conversation_id=? ORDER BY created_at, id");
            if (st.ok()) {
                bindVariant(st.s, 1, convId);
                while (st.stepRow()) {
                    chatRows.append(QVariantMap{
                        {QStringLiteral("role"), columnVariant(st.s, 0)},
                        {QStringLiteral("content"), columnVariant(st.s, 1)},
                        {QStringLiteral("created_at"), columnVariant(st.s, 2)},
                    });
                }
            }
        }
    }
    sqlite3_close(plain);

    QString err;
    auto failTxn = [this, errorOut](const QString &message) {
        execOne(m_db, QStringLiteral("ROLLBACK;"), nullptr);
        if (errorOut) {
            *errorOut = message;
        }
        return false;
    };
    if (!execOne(m_db, QStringLiteral("BEGIN;"), &err)) {
        if (errorOut) {
            *errorOut = err;
        }
        return false;
    }
    for (const char *table : {"moods", "tasks", "gratitude_entries", "companion_messages", "game_stats", "achievements"}) {
        if (!execOne(m_db, QStringLiteral("DELETE FROM %1;").arg(QString::fromLatin1(table)), &err)) {
            return failTxn(QStringLiteral("Import failed while clearing %1.").arg(QString::fromLatin1(table)));
        }
    }
    {
        Stmt st(m_db,
            "INSERT INTO moods (id, mood_key, valence, reflection, note, created_at, tz_offset_min)"
            " VALUES (?, ?, ?, ?, ?, ?, ?)");
        if (!st.ok()) {
            return failTxn(QStringLiteral("Import failed while importing moods."));
        }
        for (const QVariant &v : moodRows) {
            const QVariantMap m = v.toMap();
            bindVariant(st.s, 1, m.value(QStringLiteral("id")));
            bindVariant(st.s, 2, m.value(QStringLiteral("mood_key")));
            bindVariant(st.s, 3, m.value(QStringLiteral("valence")));
            bindVariant(st.s, 4, m.value(QStringLiteral("reflection")));
            bindVariant(st.s, 5, m.value(QStringLiteral("note")));
            bindVariant(st.s, 6, m.value(QStringLiteral("created_at")));
            bindVariant(st.s, 7, m.value(QStringLiteral("tz_offset_min")));
            if (sqlite3_step(st.s) != SQLITE_DONE) {
                return failTxn(QStringLiteral("Import failed while importing moods."));
            }
            sqlite3_reset(st.s);
            sqlite3_clear_bindings(st.s);
        }
    }
    {
        Stmt st(m_db,
            "INSERT INTO tasks (id, title, notes, due_date, priority, tags, is_completed,"
            " sort_order, created_at, updated_at, completed_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
        if (!st.ok()) {
            return failTxn(QStringLiteral("Import failed while importing tasks."));
        }
        for (const QVariant &v : taskRows) {
            const QVariantMap m = v.toMap();
            bindVariant(st.s, 1, m.value(QStringLiteral("id")));
            bindVariant(st.s, 2, m.value(QStringLiteral("title")));
            bindVariant(st.s, 3, m.value(QStringLiteral("notes")));
            bindVariant(st.s, 4, m.value(QStringLiteral("due_date")));
            bindVariant(st.s, 5, m.value(QStringLiteral("priority")));
            bindVariant(st.s, 6, m.value(QStringLiteral("tags")));
            bindVariant(st.s, 7, m.value(QStringLiteral("is_completed")));
            bindVariant(st.s, 8, m.value(QStringLiteral("sort_order")));
            bindVariant(st.s, 9, m.value(QStringLiteral("created_at")));
            bindVariant(st.s, 10, m.value(QStringLiteral("updated_at")));
            bindVariant(st.s, 11, m.value(QStringLiteral("completed_at")));
            if (sqlite3_step(st.s) != SQLITE_DONE) {
                return failTxn(QStringLiteral("Import failed while importing tasks."));
            }
            sqlite3_reset(st.s);
            sqlite3_clear_bindings(st.s);
        }
    }
    {
        Stmt st(m_db,
            "INSERT INTO gratitude_entries (id, prompt, response, reflection, duration_sec,"
            " created_at, tz_offset_min) VALUES (?, ?, ?, ?, ?, ?, ?)");
        if (!st.ok()) {
            return failTxn(QStringLiteral("Import failed while importing gratitude entries."));
        }
        for (const QVariant &v : gratitudeRows) {
            const QVariantMap m = v.toMap();
            bindVariant(st.s, 1, m.value(QStringLiteral("id")));
            bindVariant(st.s, 2, m.value(QStringLiteral("prompt")));
            bindVariant(st.s, 3, m.value(QStringLiteral("response")));
            bindVariant(st.s, 4, m.value(QStringLiteral("reflection")));
            bindVariant(st.s, 5, m.value(QStringLiteral("duration_sec")));
            bindVariant(st.s, 6, m.value(QStringLiteral("created_at")));
            bindVariant(st.s, 7, m.value(QStringLiteral("tz_offset_min")));
            if (sqlite3_step(st.s) != SQLITE_DONE) {
                return failTxn(QStringLiteral("Import failed while importing gratitude entries."));
            }
            sqlite3_reset(st.s);
            sqlite3_clear_bindings(st.s);
        }
    }
    {
        Stmt st(m_db, "INSERT INTO companion_messages (role, content, created_at) VALUES (?, ?, ?)");
        if (!st.ok()) {
            return failTxn(QStringLiteral("Import failed while importing companion chat."));
        }
        for (const QVariant &v : chatRows) {
            const QVariantMap m = v.toMap();
            bindVariant(st.s, 1, m.value(QStringLiteral("role")));
            bindVariant(st.s, 2, m.value(QStringLiteral("content")));
            bindVariant(st.s, 3, m.value(QStringLiteral("created_at")));
            if (sqlite3_step(st.s) != SQLITE_DONE) {
                return failTxn(QStringLiteral("Import failed while importing companion chat."));
            }
            sqlite3_reset(st.s);
            sqlite3_clear_bindings(st.s);
        }
    }
    {
        Stmt st(m_db,
            "INSERT INTO game_stats (game_id, variant, high_score, best_time_ms, wins, losses, draws,"
            " progress_json, updated_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)");
        if (!st.ok()) {
            return failTxn(QStringLiteral("Import failed while importing game stats."));
        }
        for (const QVariant &v : gameStatRows) {
            const QVariantMap m = v.toMap();
            bindVariant(st.s, 1, m.value(QStringLiteral("game_id")));
            bindVariant(st.s, 2, m.value(QStringLiteral("variant")));
            bindVariant(st.s, 3, m.value(QStringLiteral("high_score")));
            bindVariant(st.s, 4, m.value(QStringLiteral("best_time_ms")));
            bindVariant(st.s, 5, m.value(QStringLiteral("wins")));
            bindVariant(st.s, 6, m.value(QStringLiteral("losses")));
            bindVariant(st.s, 7, m.value(QStringLiteral("draws")));
            bindVariant(st.s, 8, m.value(QStringLiteral("progress_json")));
            bindVariant(st.s, 9, m.value(QStringLiteral("updated_at")));
            if (sqlite3_step(st.s) != SQLITE_DONE) {
                return failTxn(QStringLiteral("Import failed while importing game stats."));
            }
            sqlite3_reset(st.s);
            sqlite3_clear_bindings(st.s);
        }
    }
    {
        Stmt st(m_db, "INSERT INTO achievements (achievement_id, unlocked_at) VALUES (?, ?)");
        if (!st.ok()) {
            return failTxn(QStringLiteral("Import failed while importing achievements."));
        }
        for (const QVariant &v : achievementRows) {
            const QVariantMap m = v.toMap();
            bindVariant(st.s, 1, m.value(QStringLiteral("achievement_id")));
            bindVariant(st.s, 2, m.value(QStringLiteral("unlocked_at")));
            if (sqlite3_step(st.s) != SQLITE_DONE) {
                return failTxn(QStringLiteral("Import failed while importing achievements."));
            }
            sqlite3_reset(st.s);
            sqlite3_clear_bindings(st.s);
        }
    }
    {
        static const QStringList kPreserve = {
            QStringLiteral("pin_salt"), QStringLiteral("pin_hash"), QStringLiteral("ui_dark")};
        Stmt st(m_db,
            "INSERT INTO app_settings (key, value) VALUES (?, ?)"
            " ON CONFLICT(key) DO UPDATE SET value = excluded.value");
        if (!st.ok()) {
            return failTxn(QStringLiteral("Import failed while importing settings."));
        }
        for (const QVariant &v : settingRows) {
            const QVariantMap m = v.toMap();
            const QString key = m.value(QStringLiteral("key")).toString();
            if (kPreserve.contains(key)) {
                continue;
            }
            bindVariant(st.s, 1, key);
            bindVariant(st.s, 2, m.value(QStringLiteral("value")));
            if (sqlite3_step(st.s) != SQLITE_DONE) {
                return failTxn(QStringLiteral("Import failed while importing settings."));
            }
            sqlite3_reset(st.s);
            sqlite3_clear_bindings(st.s);
        }
    }
    {
        // Pre-vault Android builds stored best scores as app_settings
        // keys (best_snake, best_game2048, ...). Convert them into the
        // desktop game_stats table (2048 id, empty variant).
        Stmt st(m_db,
            "INSERT INTO game_stats (game_id, variant, high_score, best_time_ms, wins, losses, draws,"
            " progress_json, updated_at) VALUES (?, '', ?, NULL, 0, 0, 0, '', ?)"
            " ON CONFLICT(game_id, variant) DO UPDATE SET"
            " high_score = MAX(game_stats.high_score, excluded.high_score),"
            " updated_at = excluded.updated_at");
        if (!st.ok()) {
            return failTxn(QStringLiteral("Import failed while importing legacy best scores."));
        }
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (const QVariant &v : settingRows) {
            const QVariantMap m = v.toMap();
            const QString key = m.value(QStringLiteral("key")).toString();
            if (!key.startsWith(QStringLiteral("best_"))) {
                continue;
            }
            QString game = key.mid(5);
            if (game == QStringLiteral("game2048")) {
                game = QStringLiteral("2048");
            }
            const int score = m.value(QStringLiteral("value")).toInt();
            if (game.isEmpty() || score <= 0) {
                continue;
            }
            bindVariant(st.s, 1, game);
            bindVariant(st.s, 2, score);
            bindVariant(st.s, 3, now);
            if (sqlite3_step(st.s) != SQLITE_DONE) {
                return failTxn(QStringLiteral("Import failed while importing legacy best scores."));
            }
            sqlite3_reset(st.s);
            sqlite3_clear_bindings(st.s);
        }
    }
    if (!execOne(m_db, QStringLiteral("COMMIT;"), &err)) {
        return failTxn(err);
    }
    return true;
}

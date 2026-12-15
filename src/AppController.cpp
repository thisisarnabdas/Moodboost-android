// SPDX-License-Identifier: GPL-3.0-or-later
#include "AppController.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <thread>
#include <QDir>
#include <QFile>
#include <QDate>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QFile>
#include <QGuiApplication>
#include <QJniEnvironment>
#include <QJniObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QLocale>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>
#include <QtCore/private/qandroidextras_p.h>
#include <QSysInfo>
#include <QTimeZone>
#include <QUrlQuery>
#include <algorithm>

namespace {

QJsonDocument loadJson(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QJsonDocument::fromJson(f.readAll());
}

QString stripThinkBlocks(const QString &raw) {
    QString cleaned = raw;
    static const QRegularExpression kClosed(
        QStringLiteral("<think>.*?</think>"),
        QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
    cleaned.replace(kClosed, QString());
    const qsizetype openIdx = cleaned.indexOf(QStringLiteral("<think>"), 0, Qt::CaseInsensitive);
    if (openIdx >= 0) {
        cleaned.truncate(openIdx);
    }
    return cleaned.trimmed();
}

int estimateTokens(const QString &text) {
    return static_cast<int>((text.toUtf8().size() + 2) / 3) + 8;
}

// ---- Public Downloads via MediaStore -------------------------------------
// The app-specific Download folder is invisible to most file managers and
// awkward over USB. Publishing the .mbbackup through MediaStore puts a
// real moodboost-backup.mbbackup in the shared Download folder, where a
// PC copy on the phone is also found on import. Both directions fall
// back to the app-specific folder when MediaStore is unavailable.

QJniObject downloadsResolver() {
    QJniObject ctx = QJniObject::callStaticObjectMethod(
        "android/app/ActivityThread", "currentApplication", "()Landroid/app/Application;");
    if (!ctx.isValid()) {
        return QJniObject();
    }
    return ctx.callObjectMethod("getContentResolver", "()Landroid/content/ContentResolver;");
}

QJniObject downloadsUri() {
    return QJniObject::getStaticObjectField("android/provider/MediaStore$Downloads",
                                             "EXTERNAL_CONTENT_URI", "Landroid/net/Uri;");
}

jobjectArray makeStringArray(QJniEnvironment &env, const QStringList &values) {
    jclass stringClass = env->FindClass("java/lang/String");
    jobjectArray arr = env->NewObjectArray(values.size(), stringClass, nullptr);
    for (int i = 0; i < values.size(); ++i) {
        QJniObject s = QJniObject::fromString(values.at(i));
        env->SetObjectArrayElement(arr, i, s.object());
    }
    return arr;
}

bool publishToPublicDownloads(const QString &fileName, const QString &srcPath) {
    QFile src(srcPath);
    if (!src.open(QIODevice::ReadOnly)) {
        return false;
    }
    QJniObject resolver = downloadsResolver();
    QJniObject uri = downloadsUri();
    if (!resolver.isValid() || !uri.isValid()) {
        return false;
    }
    QJniEnvironment env;
    // Replace any older copy with the same name.
    {
        jobjectArray args = makeStringArray(env, {fileName});
        QJniObject sel = QJniObject::fromString(QStringLiteral("_display_name=?"));
        resolver.callMethod<jint>("delete",
                                  "(Landroid/net/Uri;Ljava/lang/String;[Ljava/lang/String;)I",
                                  uri.object(), sel.object(), args);
        env->DeleteLocalRef(args);
    }
    auto makeValues = [&](bool withMime, bool withPending) {
        QJniObject values("android/content/ContentValues", "()V");
        if (!values.isValid()) {
            return values;
        }
        auto putString = [&](const char *key, const QString &value) {
            QJniObject k = QJniObject::fromString(QString::fromLatin1(key));
            QJniObject v = QJniObject::fromString(value);
            values.callMethod<void>("put", "(Ljava/lang/String;Ljava/lang/String;)V",
                                    k.object(), v.object());
        };
        auto putInt = [&](const char *key, int value) {
            QJniObject k = QJniObject::fromString(QString::fromLatin1(key));
            QJniObject iv = QJniObject::callStaticObjectMethod(
                "java/lang/Integer", "valueOf", "(I)Ljava/lang/Integer;", value);
            values.callMethod<void>("put", "(Ljava/lang/String;Ljava/lang/Integer;)V",
                                    k.object(), iv.object());
        };
        putString("_display_name", fileName);
        if (withMime) {
            putString("mime_type", QStringLiteral("application/octet-stream"));
        }
        putString("relative_path", QStringLiteral("Download/"));
        if (withPending) {
            putInt("is_pending", 1);
        }
        return values;
    };
    QJniObject filesUri = QJniObject::callStaticObjectMethod(
        "android/provider/MediaStore$Files", "getContentUri",
        "(Ljava/lang/String;)Landroid/net/Uri;",
        QJniObject::fromString(QStringLiteral("external")).object());
    struct Attempt {
        bool mime;
        bool pending;
        bool useFiles;
    };
    const Attempt attempts[] = {{true, true, false}, {false, false, false}, {true, false, true}};
    QJniObject itemUri;
    bool pendingApplied = false;
    for (const Attempt &a : attempts) {
        const QJniObject &targetUri = a.useFiles ? filesUri : uri;
        if (!targetUri.isValid() || targetUri.object() == nullptr) {
            continue;
        }
        QJniObject values = makeValues(a.mime, a.pending);
        if (!values.isValid()) {
            continue;
        }
        // Raw JNI insert so the provider exception (if any) can be logged:
        // QJniObject swallows it into the stripped Qt logging channel.
        jobject insResult = nullptr;
        {
            jclass resolverClass = env->FindClass("android/content/ContentResolver");
            jmethodID insertId = env->GetMethodID(
                resolverClass, "insert",
                "(Landroid/net/Uri;Landroid/content/ContentValues;)Landroid/net/Uri;");
            jvalue args[2];
            args[0].l = targetUri.object();
            args[1].l = values.object();
            insResult = env->CallObjectMethodA(resolver.object(), insertId, args);
            if (env->ExceptionCheck()) {
                jthrowable ex = env->ExceptionOccurred();
                env->ExceptionClear();
                jmethodID toStringId = env->GetMethodID(env->FindClass("java/lang/Object"),
                                                        "toString", "()Ljava/lang/String;");
                jobject msgObj = env->CallObjectMethod(ex, toStringId);
                const char *utf = env->GetStringUTFChars(static_cast<jstring>(msgObj), nullptr);
                if (utf) {
                    env->ReleaseStringUTFChars(static_cast<jstring>(msgObj), utf);
                }
            }
        }
        itemUri = QJniObject(insResult);
        const bool got = itemUri.isValid() && itemUri.object() != nullptr;
        if (got) {
            pendingApplied = a.pending;
            break;
        }
        itemUri = QJniObject();
    }
    if (!itemUri.isValid() || itemUri.object() == nullptr) {
        return false;
    }
    QJniObject mode = QJniObject::fromString(QStringLiteral("w"));
    QJniObject stream = resolver.callObjectMethod(
        "openOutputStream", "(Landroid/net/Uri;Ljava/lang/String;)Ljava/io/OutputStream;",
        itemUri.object(), mode.object());
    if (!stream.isValid() || stream.object() == nullptr) {
        return false;
    }
    bool ok = true;
    QByteArray chunk(65536, '\0');
    while (!src.atEnd()) {
        const qint64 n = src.read(chunk.data(), chunk.size());
        if (n < 0) {
            ok = false;
            break;
        }
        if (n == 0) {
            break;
        }
        jbyteArray arr = env->NewByteArray(n);
        env->SetByteArrayRegion(arr, 0, n, reinterpret_cast<const jbyte *>(chunk.constData()));
        stream.callMethod<void>("write", "([B)V", arr);
        env->DeleteLocalRef(arr);
    }
    stream.callMethod<void>("close", "()V");
    if (!ok) {
        return false;
    }
    if (pendingApplied) {
        QJniObject doneValues("android/content/ContentValues", "()V");
        QJniObject k = QJniObject::fromString(QStringLiteral("is_pending"));
        QJniObject iv = QJniObject::callStaticObjectMethod(
            "java/lang/Integer", "valueOf", "(I)Ljava/lang/Integer;", 0);
        doneValues.callMethod<void>("put", "(Ljava/lang/String;Ljava/lang/Integer;)V",
                                    k.object(), iv.object());
        resolver.callMethod<jint>("update",
                                  "(Landroid/net/Uri;Landroid/content/ContentValues;"
                                  "Ljava/lang/String;[Ljava/lang/String;)I",
                                  itemUri.object(), doneValues.object(), nullptr, nullptr);
    }
    return true;
}

bool copyFromPublicDownloads(const QString &fileName, const QString &destPath) {
    QJniObject resolver = downloadsResolver();
    QJniObject uri = downloadsUri();
    if (!resolver.isValid() || !uri.isValid()) {
        return false;
    }
    QJniEnvironment env;
    QJniObject filesUri = QJniObject::callStaticObjectMethod(
        "android/provider/MediaStore$Files", "getContentUri",
        "(Ljava/lang/String;)Landroid/net/Uri;",
        QJniObject::fromString(QStringLiteral("external")).object());
    QJniObject itemUri;
    for (const QJniObject &targetUri : {uri, filesUri}) {
        if (!targetUri.isValid() || targetUri.object() == nullptr) {
            continue;
        }
        jobjectArray args = makeStringArray(env, {fileName});
        jobjectArray projection = makeStringArray(env, {QStringLiteral("_id")});
        QJniObject sel = QJniObject::fromString(QStringLiteral("_display_name=?"));
        QJniObject sort = QJniObject::fromString(QStringLiteral("date_modified DESC"));
        QJniObject cursor = resolver.callObjectMethod(
            "query",
            "(Landroid/net/Uri;[Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;"
            "Ljava/lang/String;)Landroid/database/Cursor;",
            targetUri.object(), projection, sel.object(), args, sort.object());
        env->DeleteLocalRef(args);
        env->DeleteLocalRef(projection);
        if (!cursor.isValid() || cursor.object() == nullptr) {
            continue;
        }
        const bool hasRow = cursor.callMethod<jboolean>("moveToFirst", "()Z");
        const jlong id = hasRow ? cursor.callMethod<jlong>("getLong", "(I)J", 0) : 0;
        cursor.callMethod<void>("close", "()V");
        if (!hasRow) {
            continue;
        }
        itemUri = QJniObject::callStaticObjectMethod(
            "android/content/ContentUris", "withAppendedId",
            "(Landroid/net/Uri;J)Landroid/net/Uri;", targetUri.object(), static_cast<jlong>(id));
        if (itemUri.isValid() && itemUri.object() != nullptr) {
            break;
        }
    }
    if (!itemUri.isValid() || itemUri.object() == nullptr) {
        return false;
    }
    QJniObject stream = resolver.callObjectMethod(
        "openInputStream", "(Landroid/net/Uri;)Ljava/io/InputStream;", itemUri.object());
    if (!stream.isValid() || stream.object() == nullptr) {
        return false;
    }
    QFile out(destPath);
    if (!out.open(QIODevice::WriteOnly)) {
        stream.callMethod<void>("close", "()V");
        return false;
    }
    jbyteArray buf = env->NewByteArray(65536);
    bool ok = true;
    qint64 total = 0;
    while (true) {
        const jint n = stream.callMethod<jint>("read", "([B)I", buf);
        if (n < 0) {
            break;
        }
        if (n == 0) {
            continue;
        }
        QByteArray chunk(n, '\0');
        env->GetByteArrayRegion(buf, 0, n, reinterpret_cast<jbyte *>(chunk.data()));
        total += out.write(chunk);
        if (out.size() != total) {
            ok = false;
            break;
        }
    }
    env->DeleteLocalRef(buf);
    stream.callMethod<void>("close", "()V");
    out.close();
    return ok && total > 0;
}

} // namespace

const QVector<AppController::MoodDef> &AppController::moodDefs() {
    // Ported from desktop src/core/Types.h allMoodDefinitions().
    static const QVector<MoodDef> defs = {
        {QStringLiteral("happy"),    QStringLiteral("Happy"),    QStringLiteral("😊"),  2,  QStringLiteral("positive"),  true},
        {QStringLiteral("sad"),      QStringLiteral("Sad"),      QStringLiteral("😢"),  -2, QStringLiteral("comfort"),   true},
        {QStringLiteral("angry"),    QStringLiteral("Angry"),    QStringLiteral("😠"),  -2, QStringLiteral("release"),   true},
        {QStringLiteral("tired"),    QStringLiteral("Tired"),    QStringLiteral("😴"),  -1, QStringLiteral("energy"),    true},
        {QStringLiteral("anxious"),  QStringLiteral("Anxious"),  QStringLiteral("😰"),  -2, QStringLiteral("grounding"), true},
        {QStringLiteral("calm"),     QStringLiteral("Calm"),     QStringLiteral("😌"),  1,  QStringLiteral("positive"),  false},
        {QStringLiteral("grateful"), QStringLiteral("Grateful"), QStringLiteral("🙏"),  2,  QStringLiteral("positive"),  false},
        {QStringLiteral("excited"),  QStringLiteral("Excited"),  QStringLiteral("🤩"),  2,  QStringLiteral("positive"),  false},
        {QStringLiteral("neutral"),  QStringLiteral("Neutral"),  QStringLiteral("😐"),  0,  QStringLiteral("balance"),   false},
        {QStringLiteral("bored"),    QStringLiteral("Bored"),    QStringLiteral("😑"),  -1, QStringLiteral("energy"),    false},
        {QStringLiteral("stressed"), QStringLiteral("Stressed"), QStringLiteral("😫"),  -2, QStringLiteral("grounding"), false},
        {QStringLiteral("lonely"),   QStringLiteral("Lonely"),   QStringLiteral("🥺"),  -2, QStringLiteral("comfort"),   false},
    };
    return defs;
}

const QVector<AppController::AchievementDef> &AppController::achievementDefinitions() {
    // Verbatim from desktop AchievementRepository::allDefinitions().
    static const QVector<AchievementDef> defs = {
        {QStringLiteral("streak_3"), QStringLiteral("3-Day Spark"), QStringLiteral("Log your mood for 3 consecutive days."), QStringLiteral("🔥")},
        {QStringLiteral("streak_7"), QStringLiteral("Week of Reflection"), QStringLiteral("Log your mood for 7 consecutive days."), QStringLiteral("🌟")},
        {QStringLiteral("streak_14"), QStringLiteral("Two-Week Habit"), QStringLiteral("Log your mood for 14 consecutive days."), QStringLiteral("💪")},
        {QStringLiteral("streak_30"), QStringLiteral("30-Day Dedication"), QStringLiteral("Log your mood for 30 consecutive days."), QStringLiteral("🏆")},
        {QStringLiteral("streak_60"), QStringLiteral("60-Day Steadfast"), QStringLiteral("Log your mood for 60 consecutive days."), QStringLiteral("💎")},
        {QStringLiteral("streak_100"), QStringLiteral("Century Club"), QStringLiteral("Log your mood for 100 consecutive days."), QStringLiteral("👑")},
        {QStringLiteral("streak_365"), QStringLiteral("Full Year of Mindfulness"), QStringLiteral("Log your mood for 365 consecutive days."), QStringLiteral("🌈")},
        {QStringLiteral("snake_100"), QStringLiteral("Snake Charmer"), QStringLiteral("Score 100 or more points in Snake."), QStringLiteral("🐍")},
        {QStringLiteral("snake_500"), QStringLiteral("Serpent Master"), QStringLiteral("Score 500 or more points in Snake."), QStringLiteral("🐉")},
        {QStringLiteral("ttt_hard_win"), QStringLiteral("Grand Tactician"), QStringLiteral("Win a game of Tic-Tac-Toe on Hard difficulty."), QStringLiteral("⭕")},
        {QStringLiteral("memory_fast"), QStringLiteral("Sharp Mind"), QStringLiteral("Complete Memory Match in record time."), QStringLiteral("🧠")},
        {QStringLiteral("2048_512"), QStringLiteral("Rising Powers"), QStringLiteral("Reach the 512 tile in 2048."), QStringLiteral("🔢")},
        {QStringLiteral("2048_2048"), QStringLiteral("2048 Champion"), QStringLiteral("Reach the 2048 tile in 2048."), QStringLiteral("🎯")},
        {QStringLiteral("minesweeper_win"), QStringLiteral("Mine Clearer"), QStringLiteral("Clear a Minesweeper board."), QStringLiteral("🚩")},
        {QStringLiteral("tetris_1000"), QStringLiteral("Block Architect"), QStringLiteral("Score 1,000 or more points in Tetris."), QStringLiteral("🧱")},
    };
    return defs;
}

const AppController::AchievementDef *AppController::achievementDefinitionFor(const QString &id) {
    for (const AchievementDef &d : achievementDefinitions()) {
        if (d.id == id) {
            return &d;
        }
    }
    return nullptr;
}

bool AppController::unlockAchievementInternal(const QString &achievementId) {
    if (!ensureDb() || achievementId.isEmpty()) {
        return false;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!m_db.unlockAchievement(achievementId, now)) {
        return false;
    }
    const AchievementDef *def = achievementDefinitionFor(achievementId);
    QVariantMap rec;
    rec.insert(QStringLiteral("achievementId"), achievementId);
    rec.insert(QStringLiteral("id"), achievementId);
    rec.insert(QStringLiteral("title"), def ? def->title : achievementId);
    rec.insert(QStringLiteral("description"), def ? def->description : QString());
    rec.insert(QStringLiteral("emoji"), def ? def->emoji : QStringLiteral("🏅"));
    rec.insert(QStringLiteral("unlockedAt"), now);
    rec.insert(QStringLiteral("dateLabel"),
               QDateTime::fromMSecsSinceEpoch(now).toString(QStringLiteral("yyyy-MM-dd")));
    m_achievements.prepend(rec);
    return true;
}

void AppController::refreshAchievements() {
    m_achievements.clear();
    if (!m_vaultUnlocked || !m_db.isOpen()) {
        return;
    }
    for (const QVariant &v : m_db.fetchAchievements()) {
        QVariantMap rec = v.toMap();
        const QString id = rec.value(QStringLiteral("achievementId")).toString();
        const AchievementDef *def = achievementDefinitionFor(id);
        rec.insert(QStringLiteral("id"), id);
        rec.insert(QStringLiteral("title"), def ? def->title : id);
        rec.insert(QStringLiteral("description"), def ? def->description : QString());
        rec.insert(QStringLiteral("emoji"), def ? def->emoji : QStringLiteral("🏅"));
        const qint64 at = rec.value(QStringLiteral("unlockedAt")).toLongLong();
        rec.insert(QStringLiteral("dateLabel"),
                   at > 0 ? QDateTime::fromMSecsSinceEpoch(at).toString(QStringLiteral("yyyy-MM-dd")) : QString());
        m_achievements.append(rec);
    }
}

QString AppController::groupForMood(const QString &moodKey) {
    for (const MoodDef &d : moodDefs()) {
        if (d.key == moodKey) {
            return d.group;
        }
    }
    return QStringLiteral("positive");
}

int AppController::valenceForMood(const QString &moodKey) {
    for (const MoodDef &d : moodDefs()) {
        if (d.key == moodKey) {
            return d.valence;
        }
    }
    return 0;
}

int AppController::tzOffsetMinutesNow() {
    return QDateTime::currentDateTime().offsetFromUtc() / 60;
}

QString AppController::normalize(const QString &input) {
    QString s = input.toLower();
    for (int i = 0; i < s.size(); ++i) {
        const QChar c = s.at(i);
        if (c == QLatin1Char('-') || c == QLatin1Char('_') || c.isPunct()) {
            s[i] = QLatin1Char(' ');
        }
    }
    static const QRegularExpression kMultiSpace(QStringLiteral("\\s+"));
    s.replace(kMultiSpace, QStringLiteral(" "));
    return s.trimmed();
}

QString AppController::normalizeTaskTags(const QString &rawTags) {
    // Desktop TaskRepository::normalizeTags, verbatim.
    static const QRegularExpression kSeparatorRe(QStringLiteral("[,\\s]+"));
    const QStringList tokens = rawTags.split(kSeparatorRe, Qt::SkipEmptyParts);

    QSet<QString> seen;
    QStringList normalized;
    normalized.reserve(tokens.size());

    for (const QString &raw : tokens) {
        QString tag = raw.trimmed().toLower();
        if (tag.isEmpty()) {
            continue;
        }
        if (!tag.startsWith(QLatin1Char('#'))) {
            tag.prepend(QLatin1Char('#'));
        }
        if (tag.size() <= 1) {
            continue;
        }
        if (!seen.contains(tag)) {
            seen.insert(tag);
            normalized.append(tag);
        }
    }
    return normalized.join(QLatin1Char(','));
}

AppController::AppController(QObject *parent)
    : QObject(parent) {
    m_torChat = new TorChat(this);
    m_ai = new AiCompanion(this);
    connect(m_ai, &AiCompanion::generationFinished, this, &AppController::onAiFinished);
    connect(m_ai, &AiCompanion::generationFailed, this, &AppController::onAiFailed);
    m_net = new QNetworkAccessManager(this);

    QVariantList defList;
    for (const MoodDef &d : moodDefs()) {
        defList.append(QVariantMap{
            {QStringLiteral("key"), d.key},
            {QStringLiteral("label"), d.label},
            {QStringLiteral("emoji"), d.emoji},
            {QStringLiteral("valence"), d.valence},
            {QStringLiteral("group"), d.group},
            {QStringLiteral("primary"), d.primary},
        });
    }
    m_moodDefinitions = defList;

    loadBundledContent();
    loadHelplines();

    // Vault state: no database access until unlock/create. Theme comes
    // from the plaintext vault.meta UI prefs (desktop parity).
    {
        const Vault::UiPrefs prefs = m_vault.readUiPrefs();
        if (prefs.theme == QLatin1String("dark")) {
            m_darkMode = true;
        }
        const QString dbPath = m_vault.databasePath();
        if (QFileInfo::exists(dbPath) && QFileInfo(dbPath).size() > 0 && !m_vault.vaultExists()
            && !Database::isEncryptedOnDisk(dbPath)) {
            // Pre-vault plain SQLite DB from earlier Android builds:
            // keep it aside at create time and migrate rows into the vault.
            m_legacyPending = true;
            m_legacyPlainPath = dbPath;
        }
    }
    m_backoffTimer.setInterval(1000);
    connect(&m_backoffTimer, &QTimer::timeout, this, [this]() {
        const int rem = m_vault.remainingBackoffSeconds();
        if (rem != m_vaultBackoffSeconds) {
            m_vaultBackoffSeconds = rem;
            emit dataChanged();
        }
        if (rem <= 0) {
            m_backoffTimer.stop();
        }
    });

    m_dailyAffirmation = deterministicAffirmation();
    const QDate today = QDate::currentDate();
    if (!m_gratitudePrompts.isEmpty()) {
        m_gratitudePrompt = m_gratitudePrompts.at(today.dayOfYear() % m_gratitudePrompts.size());
    }

    reload();

}

bool AppController::ensureDb() {
    m_dbOk = m_vaultUnlocked && m_db.isOpen();
    return m_dbOk;
}

void AppController::loadBundledContent() {
    const QJsonArray arr = loadJson(QStringLiteral(":/data/affirmations.json")).array();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        const QString group = o.value(QStringLiteral("group")).toString();
        const QString text = o.value(QStringLiteral("text")).toString().trimmed();
        if (!text.isEmpty()) {
            m_affirmationsByGroup[group].append(text);
            m_allAffirmations.append(text);
        }
    }

    const QJsonArray arrBn = loadJson(QStringLiteral(":/data/affirmations_bn.json")).array();
    for (const QJsonValue &v : arrBn) {
        const QJsonObject o = v.toObject();
        const QString group = o.value(QStringLiteral("group")).toString();
        const QString text = o.value(QStringLiteral("text")).toString().trimmed();
        if (!text.isEmpty()) {
            m_affirmationsBnByGroup[group].append(text);
            m_allAffirmationsBn.append(text);
        }
    }

    const QJsonArray prompts = loadJson(QStringLiteral(":/data/gratitude_prompts.json")).array();
    for (const QJsonValue &v : prompts) {
        const QString p = v.toString().trimmed();
        if (!p.isEmpty()) {
            m_gratitudePrompts.append(p);
        }
    }
}

void AppController::loadHelplines() {
    const QJsonObject root = loadJson(QStringLiteral(":/data/helplines.json")).object();
    const QJsonArray countries = root.value(QStringLiteral("countries")).toArray();
    for (const QJsonValue &cv : countries) {
        const QJsonObject c = cv.toObject();
        const QString country = c.value(QStringLiteral("name")).toString();
        const QString emergency = c.value(QStringLiteral("emergency")).toString();
        for (const QJsonValue &sv : c.value(QStringLiteral("services")).toArray()) {
            const QJsonObject s = sv.toObject();
            m_helplines.append(QVariantMap{
                {QStringLiteral("country"), country},
                {QStringLiteral("emergency"), emergency},
                {QStringLiteral("serviceName"), s.value(QStringLiteral("name")).toString()},
                {QStringLiteral("phone"), s.value(QStringLiteral("phone")).toString()},
                {QStringLiteral("sms"), s.value(QStringLiteral("sms")).toString()},
                {QStringLiteral("hours"), s.value(QStringLiteral("hours")).toString()},
                {QStringLiteral("url"), s.value(QStringLiteral("url")).toString()},
            });
        }
    }
    if (m_helplines.isEmpty()) {
        m_helplines.append(QVariantMap{
            {QStringLiteral("country"), QStringLiteral("International")},
            {QStringLiteral("emergency"), QStringLiteral("112")},
            {QStringLiteral("serviceName"), QStringLiteral("Find A Helpline")},
            {QStringLiteral("phone"), QString()},
            {QStringLiteral("sms"), QString()},
            {QStringLiteral("hours"), QStringLiteral("24/7")},
            {QStringLiteral("url"), QStringLiteral("https://findahelpline.com/")},
        });
    }
}

QString AppController::deterministicAffirmationForMood(const QString &moodKey) const {
    QString group = QStringLiteral("positive");
    if (!moodKey.isEmpty()) {
        group = groupForMood(moodKey);
    }
    const bool useBn = QLocale::system().language() == QLocale::Bengali;
    QStringList list = useBn ? m_affirmationsBnByGroup.value(group) : m_affirmationsByGroup.value(group);
    if (list.isEmpty()) {
        list = useBn ? m_allAffirmationsBn : m_allAffirmations;
    }
    if (list.isEmpty()) {
        list = m_allAffirmations;
    }
    if (list.isEmpty()) {
        return QStringLiteral("You are doing better than you think. One small step at a time.");
    }
    const QDate d = QDate::currentDate();
    const int idx = (d.dayOfYear() * 97 + d.year() * 13 + group.size() * 7) % list.size();
    return list.at(idx);
}

QString AppController::deterministicAffirmation() const {
    return deterministicAffirmationForMood(m_todayMoodKey);
}

void AppController::reload() {
    if (!m_vaultUnlocked || !m_db.isOpen()) {
        m_moodEntries.clear();
        m_tasks.clear();
        m_gratitudeEntries.clear();
        m_chatMessages.clear();
        m_trend7.clear();
        m_moodCounts.clear();
        m_achievements.clear();
        m_streakDays = 0;
        m_longestStreak = 0;
        m_totalEntries = 0;
        m_daysSinceFirstEntry = 0;
        m_averageEntriesPerDay = 0.0;
        m_openTasks = 0;
        m_todayMoodKey.clear();
        // Journal logger state does not survive a lock (desktop
        // clearForLock): no last entry, no pending reflection preview.
        m_lastMoodEntryId = 0;
        m_pendingMoodReflectionId = 0;
        m_moodReflectionPreview.clear();
        m_moodReflectionCrisis = false;
        m_moodReflectionBusy = false;
        m_dbOk = false;
        emit dataChanged();
        return;
    }
    m_dbOk = true;

    // Enrich mood rows with label/emoji for QML.
    m_moodEntries = m_db.fetchMoods();
    for (QVariant &v : m_moodEntries) {
        QVariantMap m = v.toMap();
        const QString key = m.value(QStringLiteral("moodKey")).toString();
        QString label = key;
        QString emoji = QStringLiteral("🙂");
        for (const MoodDef &d : moodDefs()) {
            if (d.key == key) {
                label = d.label;
                emoji = d.emoji;
                break;
            }
        }
        m.insert(QStringLiteral("label"), label);
        m.insert(QStringLiteral("emoji"), emoji);
        v = m;
    }

    m_tasks = m_db.fetchTasks();
    m_gratitudeEntries = m_db.fetchGratitude();
    m_chatMessages = m_db.fetchChat();

    refreshAchievements();
    computeStats();
    emit dataChanged();
}

void AppController::computeStats() {
    m_totalEntries = static_cast<int>(m_moodEntries.size());
    m_todayMoodKey.clear();
    m_openTasks = 0;
    for (const QVariant &v : m_tasks) {
        if (!v.toMap().value(QStringLiteral("isCompleted")).toBool()) {
            ++m_openTasks;
        }
    }

    const QDate today = QDate::currentDate();
    QSet<QDate> uniqueDates;
    QMap<QString, int> countsByKey;
    QMap<QDate, QPair<double, int>> daySumCount; // date -> (valence sum, count)

    for (const QVariant &v : m_moodEntries) {
        const QVariantMap m = v.toMap();
        const QString iso = m.value(QStringLiteral("isoDate")).toString();
        const QDate d = QDate::fromString(iso, Qt::ISODate);
        if (d.isValid()) {
            uniqueDates.insert(d);
            auto it = daySumCount.find(d);
            if (it == daySumCount.end()) {
                daySumCount.insert(d, {m.value(QStringLiteral("valence")).toDouble(), 1});
            } else {
                it.value().first += m.value(QStringLiteral("valence")).toDouble();
                it.value().second += 1;
            }
        }
        countsByKey[m.value(QStringLiteral("moodKey")).toString()] += 1;
    }

    if (!m_moodEntries.isEmpty()) {
        const QVariantMap first = m_moodEntries.first().toMap();
        if (first.value(QStringLiteral("isoDate")).toString()
            == today.toString(Qt::ISODate)) {
            m_todayMoodKey = first.value(QStringLiteral("moodKey")).toString();
        }
    }

    // Streaks, same rules as desktop StreakService.
    QVector<QDate> sortedDates(uniqueDates.begin(), uniqueDates.end());
    std::sort(sortedDates.begin(), sortedDates.end());
    if (!sortedDates.isEmpty()) {
        m_daysSinceFirstEntry = qMax(1, static_cast<int>(sortedDates.first().daysTo(today)) + 1);
        m_averageEntriesPerDay = static_cast<double>(m_totalEntries) / static_cast<double>(m_daysSinceFirstEntry);
    } else {
        m_daysSinceFirstEntry = 0;
        m_averageEntriesPerDay = 0.0;
    }
    int longest = 0;
    int run = 0;
    for (int i = 0; i < sortedDates.size(); ++i) {
        if (i > 0 && sortedDates.at(i - 1).daysTo(sortedDates.at(i)) == 1) {
            ++run;
        } else {
            run = 1;
        }
        longest = std::max(longest, run);
    }
    m_longestStreak = longest;

    QDate cursor;
    if (uniqueDates.contains(today)) {
        cursor = today;
    } else if (uniqueDates.contains(today.addDays(-1))) {
        cursor = today.addDays(-1);
    }
    int current = 0;
    while (cursor.isValid() && uniqueDates.contains(cursor)) {
        ++current;
        cursor = cursor.addDays(-1);
    }
    m_streakDays = current;

    // Streak achievements (desktop StreakService::evaluateAndAwardMilestones):
    // awarded when longest or current streak reaches a milestone.
    const int bestStreak = std::max(m_longestStreak, m_streakDays);
    for (const int milestone : {3, 7, 14, 30, 60, 100, 365}) {
        if (bestStreak >= milestone) {
            unlockAchievementInternal(QStringLiteral("streak_%1").arg(milestone));
        }
    }

    // Last-7-days trend (oldest -> newest).
    m_trend7.clear();
    for (int back = 6; back >= 0; --back) {
        const QDate d = today.addDays(-back);
        const auto it = daySumCount.constFind(d);
        QVariantMap point;
        point.insert(QStringLiteral("label"), d.toString(QStringLiteral("ddd")));
        point.insert(QStringLiteral("dateLabel"), d.toString(QStringLiteral("dd MMM")));
        point.insert(QStringLiteral("isoDate"), d.toString(Qt::ISODate));
        if (it != daySumCount.constEnd() && it.value().second > 0) {
            point.insert(QStringLiteral("avg"), it.value().first / it.value().second);
            point.insert(QStringLiteral("count"), it.value().second);
            point.insert(QStringLiteral("has"), true);
        } else {
            point.insert(QStringLiteral("avg"), 0.0);
            point.insert(QStringLiteral("count"), 0);
            point.insert(QStringLiteral("has"), false);
        }
        m_trend7.append(point);
    }

    // Mood distribution, most frequent first.
    m_moodCounts.clear();
    QVector<QPair<QString, int>> pairs;
    for (auto it = countsByKey.constBegin(); it != countsByKey.constEnd(); ++it) {
        pairs.append({it.key(), it.value()});
    }
    std::sort(pairs.begin(), pairs.end(),
              [](const QPair<QString, int> &a, const QPair<QString, int> &b) {
                  return a.second > b.second;
              });
    for (const auto &pr : pairs) {
        QString label = pr.first;
        QString emoji = QStringLiteral("🙂");
        for (const MoodDef &d : moodDefs()) {
            if (d.key == pr.first) {
                label = d.label;
                emoji = d.emoji;
                break;
            }
        }
        m_moodCounts.append(QVariantMap{
            {QStringLiteral("key"), pr.first},
            {QStringLiteral("label"), label},
            {QStringLiteral("emoji"), emoji},
            {QStringLiteral("count"), pr.second},
        });
    }
}

// ---- Moods ---------------------------------------------------------------

bool AppController::addMood(const QString &moodKey, const QString &note) {
    if (!ensureDb() || moodKey.isEmpty()) {
        return false;
    }
    const bool ok = m_db.insertMood(moodKey, valenceForMood(moodKey), note.trimmed(),
                                    QDateTime::currentMSecsSinceEpoch(), tzOffsetMinutesNow());
    if (ok) {
        // Desktop MoodJournalWidget::onSaveEntry: remember the just-logged
        // entry (the Reflect button acts on it) and hide any old reflection.
        m_lastMoodEntryId = m_db.lastInsertRowid();
        m_pendingMoodReflectionId = 0;
        m_moodReflectionPreview.clear();
        m_moodReflectionCrisis = false;
        m_moodReflectionBusy = false;
        m_dailyAffirmation = deterministicAffirmationForMood(moodKey);
        reload();
    }
    return ok;
}

bool AppController::updateMood(qint64 id, const QString &moodKey, const QString &note) {
    if (!ensureDb() || id <= 0 || moodKey.isEmpty()) {
        return false;
    }
    // Desktop edit dialog: new mood key + valence from its definition.
    const bool ok = m_db.updateMood(id, moodKey, valenceForMood(moodKey), note.trimmed());
    if (ok) {
        reload();
    }
    return ok;
}

bool AppController::deleteMood(qint64 id) {
    if (!ensureDb()) {
        return false;
    }
    const bool ok = m_db.deleteMood(id);
    if (ok) {
        // Desktop: deleting the last logged entry also hides the reflect
        // button and any reflection card for it.
        if (id == m_lastMoodEntryId) {
            m_lastMoodEntryId = 0;
            m_pendingMoodReflectionId = 0;
            m_moodReflectionPreview.clear();
            m_moodReflectionCrisis = false;
            m_moodReflectionBusy = false;
        }
        reload();
    }
    return ok;
}

bool AppController::reflectMood(qint64 entryId, const QString &text) {
    const QString trimmed = text.trimmed();
    if (entryId <= 0 || trimmed.isEmpty() || !ensureDb() || m_moodReflectionBusy
        || (m_ai && m_ai->busy())) {
        return false;
    }
    // Same deterministic pipeline as chat/gratitude reflection (desktop
    // requestReflection), but the result is only previewed here: the
    // journal card shows it and the user chooses Save or Dismiss, exactly
    // like desktop MoodJournalWidget.
    auto finishWith = [this, entryId](const QString &reply, bool crisis) {
        m_pendingMoodReflectionId = entryId;
        m_moodReflectionPreview = reply;
        m_moodReflectionCrisis = crisis;
        m_moodReflectionBusy = false;
        emit dataChanged();
        return true;
    };
    const moodboost::CrisisAssessment assessment = m_safety.assessTurn(trimmed);
    if (assessment.crisis) {
        return finishWith(m_safety.crisisResponse(assessment.language), true);
    }
    if (m_safety.isPromptInjection(trimmed)) {
        return finishWith(m_safety.injectionResponse(assessment.language), false);
    }
    const QString approved = m_safety.approvedResponse(trimmed);
    if (!approved.isEmpty()) {
        return finishWith(approved, false);
    }
    if (assessment.supportive) {
        return finishWith(m_safety.supportiveResponse(assessment.language), false);
    }
    if (m_safety.isNonEnglish(trimmed)) {
        return finishWith(m_safety.languageGateResponse(), false);
    }
    if (m_ai && m_ai->isReady()) {
        QString sys = m_ai->activeUseNoThink() ? QStringLiteral("/no_think\n") : QString();
        sys += QStringLiteral(
            "You are a warm, non-clinical wellness reflection helper. "
            "Offer 2 to 4 supportive, gentle sentences reflecting on the user's note. "
            "Do not give advice, diagnose, comment on medication, give medical guidance, or claim to be human. "
            "Reply in English only. "
            "Sound warm and human, with simple everyday words. Avoid em dashes. "
            "Safety decisions are handled outside this model.");
        const QString user = QStringLiteral("Please share a brief, supportive reflection on my mood journal entry:\n%1")
                                 .arg(trimmed);
        const QString prompt = QStringLiteral("<|im_start|>system\n%1<|im_end|>\n<|im_start|>user\n%2<|im_end|>\n<|im_start|>assistant\n")
                                   .arg(sys, user);
        m_pendingMoodReflectionId = entryId;
        m_moodReflectionPreview.clear();
        m_moodReflectionCrisis = false;
        m_moodReflectionBusy = true;
        emit dataChanged();
        if (m_ai->generateChat(prompt, 150)) {
            return true; // preview lands via onAiFinished()
        }
        m_pendingMoodReflectionId = 0;
        m_moodReflectionBusy = false;
    }
    return finishWith(m_safety.resourceLimitedResponse(QStringLiteral("en")), false);
}

bool AppController::saveMoodReflection(qint64 entryId, const QString &text) {
    if (!ensureDb() || entryId <= 0 || text.trimmed().isEmpty()) {
        return false;
    }
    // Desktop MoodJournalWidget::onSaveReflectionClicked.
    const bool ok = m_db.setMoodReflection(entryId, text.trimmed());
    if (ok) {
        reload();
    }
    return ok;
}

void AppController::dismissMoodReflection() {
    // Desktop dismiss button: hide the card, drop the pending text.
    m_pendingMoodReflectionId = 0;
    m_moodReflectionPreview.clear();
    m_moodReflectionCrisis = false;
    m_moodReflectionBusy = false;
    emit dataChanged();
}

// ---- Tasks ---------------------------------------------------------------

bool AppController::addTask(const QString &title, int priority, const QString &dueDateIso) {
    if (!ensureDb() || title.trimmed().isEmpty()) {
        return false;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const int p = qBound(0, priority, 2);
    const bool ok = m_db.insertTask(title.trimmed(), p, dueDateIso.trimmed(), now, now);
    if (ok) {
        reload();
    }
    return ok;
}

bool AppController::addTaskFull(const QString &title, const QString &notes, const QString &dueDateIso,
                                int priority, const QString &tags, bool completed) {
    if (!ensureDb() || title.trimmed().isEmpty()) {
        return false;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const int p = qBound(0, priority, 2);
    const bool ok = m_db.insertTaskFull(title.trimmed(), notes.trimmed(), dueDateIso.trimmed(), p,
                                        normalizeTaskTags(tags), completed, now, now, now);
    if (ok) {
        reload();
    }
    return ok;
}

bool AppController::updateTask(qint64 id, const QString &title, const QString &notes,
                               const QString &dueDateIso, int priority, const QString &tags,
                               bool completed) {
    if (!ensureDb() || id <= 0 || title.trimmed().isEmpty()) {
        return false;
    }
    const int p = qBound(0, priority, 2);
    const bool ok = m_db.updateTask(id, title.trimmed(), notes.trimmed(), dueDateIso.trimmed(), p,
                                    normalizeTaskTags(tags), completed,
                                    QDateTime::currentMSecsSinceEpoch());
    if (ok) {
        reload();
    }
    return ok;
}

bool AppController::reorderTasks(const QVariantList &orderedIds) {
    if (!ensureDb() || orderedIds.isEmpty()) {
        return false;
    }
    const bool ok = m_db.reorderTasks(orderedIds);
    if (ok) {
        reload();
    }
    return ok;
}

bool AppController::toggleTask(qint64 id, bool completed) {
    if (!ensureDb()) {
        return false;
    }
    const bool ok = m_db.setTaskCompleted(id, completed, QDateTime::currentMSecsSinceEpoch());
    if (ok) {
        reload();
    }
    return ok;
}

bool AppController::deleteTask(qint64 id) {
    if (!ensureDb()) {
        return false;
    }
    const bool ok = m_db.deleteTask(id);
    if (ok) {
        reload();
    }
    return ok;
}

// ---- Gratitude / affirmations --------------------------------------------

bool AppController::addGratitude(const QString &response) {
    if (!ensureDb() || response.trimmed().isEmpty()) {
        return false;
    }
    const bool ok = m_db.insertGratitude(m_gratitudePrompt, response.trimmed(),
                                         QDateTime::currentMSecsSinceEpoch(), tzOffsetMinutesNow());
    if (ok) {
        reload();
    }
    return ok;
}

bool AppController::reflectGratitude(qint64 entryId, const QString &text) {
    const QString trimmed = text.trimmed();
    if (entryId <= 0 || trimmed.isEmpty() || !ensureDb() || (m_ai && m_ai->busy())) {
        return false;
    }
    // Same deterministic pipeline as chat (desktop requestReflection):
    // crisis -> injection -> advice templates -> supportive -> language
    // gate, all before any model use and without a model-readiness gate.
    auto finishWith = [this, entryId](const QString &reply, bool crisis) {
        m_db.setGratitudeReflection(entryId, reply);
        m_crisisAlert = crisis;
        reload();
        return true;
    };
    const moodboost::CrisisAssessment assessment = m_safety.assessTurn(trimmed);
    if (assessment.crisis) {
        return finishWith(m_safety.crisisResponse(assessment.language), true);
    }
    if (m_safety.isPromptInjection(trimmed)) {
        return finishWith(m_safety.injectionResponse(assessment.language), false);
    }
    const QString approved = m_safety.approvedResponse(trimmed);
    if (!approved.isEmpty()) {
        return finishWith(approved, false);
    }
    if (assessment.supportive) {
        return finishWith(m_safety.supportiveResponse(assessment.language), false);
    }
    if (m_safety.isNonEnglish(trimmed)) {
        return finishWith(m_safety.languageGateResponse(), false);
    }
    if (m_ai && m_ai->isReady()) {
        QString sys = m_ai->activeUseNoThink() ? QStringLiteral("/no_think\n") : QString();
        sys += QStringLiteral(
            "You are a warm, non-clinical wellness reflection helper. "
            "Offer 2 to 4 supportive, gentle sentences reflecting on the user's note. "
            "Do not give advice, diagnose, comment on medication, give medical guidance, or claim to be human. "
            "Reply in English only. "
            "Sound warm and human, with simple everyday words. Avoid em dashes. "
            "Safety decisions are handled outside this model.");
        const QString user = QStringLiteral("Please share a brief, supportive reflection on my gratitude entry:\n%1")
                                 .arg(trimmed);
        const QString prompt = QStringLiteral("<|im_start|>system\n%1<|im_end|>\n<|im_start|>user\n%2<|im_end|>\n<|im_start|>assistant\n")
                                   .arg(sys, user);
        m_pendingReflectionId = entryId;
        if (m_ai->generateChat(prompt, 150)) {
            return true; // result lands via onAiFinished()
        }
        m_pendingReflectionId = 0;
    }
    return finishWith(m_safety.resourceLimitedResponse(QStringLiteral("en")), false);
}

QString AppController::newGratitudePrompt() {
    if (m_gratitudePrompts.isEmpty()) {
        return m_gratitudePrompt;
    }
    QString next = m_gratitudePrompt;
    for (int i = 0; i < 5 && next == m_gratitudePrompt; ++i) {
        next = m_gratitudePrompts.at(
            QRandomGenerator::global()->bounded(static_cast<qsizetype>(m_gratitudePrompts.size())));
    }
    m_gratitudePrompt = next;
    emit dataChanged();
    return next;
}

void AppController::refreshAffirmation() {
    QString group = m_todayMoodKey.isEmpty() ? QStringLiteral("positive")
                                             : groupForMood(m_todayMoodKey);
    const bool useBn = QLocale::system().language() == QLocale::Bengali;
    QStringList list = useBn ? m_affirmationsBnByGroup.value(group) : m_affirmationsByGroup.value(group);
    if (list.isEmpty()) {
        list = useBn ? m_allAffirmationsBn : m_allAffirmations;
    }
    if (list.isEmpty()) {
        list = m_allAffirmations;
    }
    if (list.isEmpty()) {
        return;
    }
    ++m_refreshCounter;
    const int idx = (QRandomGenerator::global()->bounded(static_cast<qsizetype>(list.size()))
                     + m_refreshCounter)
        % list.size();
    m_dailyAffirmation = list.at(idx);
    emit dataChanged();
}

// ---- Companion -----------------------------------------------------------

QString AppController::sendCompanion(const QString &text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty() || !ensureDb() || (m_ai && m_ai->busy())) {
        return {};
    }
    const QVariantList historyBefore = m_chatMessages; // prior turns (prompt)
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    m_db.insertChat(QStringLiteral("user"), trimmed, now);

    // Deterministic safety pipeline (ported from desktop AIService):
    // crisis -> injection -> advice templates -> supportive -> language
    // gate. Fixed texts come from SafetyFilter; the LLM is skipped on
    // every one of these paths, with or without a downloaded model.
    auto finishWith = [this, now](const QString &reply, bool crisis) {
        m_db.insertChat(QStringLiteral("assistant"), reply, now + 1);
        m_crisisAlert = crisis;
        m_chatMessages = m_db.fetchChat();
        emit dataChanged();
        return reply;
    };

    const moodboost::CrisisAssessment assessment = m_safety.assessTurn(trimmed);
    if (assessment.crisis) {
        return finishWith(m_safety.crisisResponse(assessment.language), true);
    }
    if (m_safety.isPromptInjection(trimmed)) {
        return finishWith(m_safety.injectionResponse(assessment.language), false);
    }
    const QString approved = m_safety.approvedResponse(trimmed);
    if (!approved.isEmpty()) {
        return finishWith(approved, false);
    }
    if (assessment.supportive) {
        return finishWith(m_safety.supportiveResponse(assessment.language), false);
    }
    if (m_safety.isNonEnglish(trimmed)) {
        return finishWith(m_safety.languageGateResponse(), false);
    }

    // English supportive-listening text only reaches the model, and only
    // when it is downloaded and the device has enough RAM (templates-only
    // notice otherwise, exactly like the desktop dispatch gate).
    if (m_ai && m_ai->isReady()) {
        QString moodLabelValue;
        for (const MoodDef &d : moodDefs()) {
            if (d.key == m_todayMoodKey) {
                moodLabelValue = d.label;
                break;
            }
        }
        QString system = m_ai->activeUseNoThink() ? QStringLiteral("/no_think\n") : QString();
        system += QStringLiteral(
            "You are Moodboost Companion, an offline, privacy-first supportive-listening assistant. "
            "Your only job is to listen warmly, reflect briefly (2 to 5 sentences), and encourage the person. "
            "Do not give advice of any kind. Never diagnose medical or mental health conditions, "
            "never prescribe or advise starting, stopping, or changing medication or dose, "
            "never provide therapy techniques or treatment plans, "
            "and never claim to be human or a licensed therapist. "
            "If the user asks for medical, diagnostic, medication, or treatment advice, briefly say you cannot "
            "help with that, that a qualified professional can, and suggest Support Resources. "
            "Reply in English only. "
            "Safety decisions are handled outside this model; simply respond as a warm, non-clinical listener. "
            "Encourage reaching out to qualified professionals or trusted people for serious challenges. "
            "Write like a real person talking gently. Use simple, everyday words and natural short sentences, "
            "with contractions when they fit. Avoid em dashes and overly formal or list-like wording. "
            "Name the feeling you hear before offering anything else, and don't rush to solutions.");
        if (!moodLabelValue.isEmpty()) {
            system += QStringLiteral("\nUser's latest logged mood: %1.").arg(moodLabelValue);
        }

        // Trimmed ChatML history (newest kept), budget 1648 prompt tokens (2048 context - 400 reserved, like desktop).
        QStringList keptRoles;
        QStringList keptContents;
        int used = estimateTokens(system) + estimateTokens(trimmed) + 24;
        for (int i = historyBefore.size() - 1; i >= 0; --i) {
            const QVariantMap msg = historyBefore.at(i).toMap();
            const QString content = msg.value(QStringLiteral("content")).toString();
            const int cost = estimateTokens(content);
            if (used + cost > 1648) {
                break;
            }
            used += cost;
            keptRoles.prepend(msg.value(QStringLiteral("role")).toString());
            keptContents.prepend(content);
        }
        QString prompt = QStringLiteral("<|im_start|>system\n%1<|im_end|>\n").arg(system);
        for (int i = 0; i < keptRoles.size(); ++i) {
            prompt += QStringLiteral("<|im_start|>") + keptRoles.at(i) + QStringLiteral("\n")
                      + keptContents.at(i) + QStringLiteral("<|im_end|>\n");
        }
        prompt += QStringLiteral("<|im_start|>user\n%1<|im_end|>\n<|im_start|>assistant\n").arg(trimmed);

        m_pendingAiUserText = trimmed;
        m_crisisAlert = false;
        m_chatMessages = m_db.fetchChat();
        emit dataChanged();
        if (m_ai->generateChat(prompt, 400)) {
            return QString(); // buffered reply arrives via onAiFinished()
        }
    }

    return finishWith(m_safety.resourceLimitedResponse(QStringLiteral("en")), false);
}

void AppController::onAiFinished(const QString &text) {
    if (!ensureDb()) {
        return;
    }
    // Output filter (blocklist + classifier + English-only gate). Blocked
    // output has already been replaced with the safe fallback inside
    // SafetyFilter; supportive crisis-topic mentions pass through but
    // set crisisDetected so the support banner can surface.
    const moodboost::FilteredOutputResult filtered = m_safety.filterModelOutput(text);
    QString clean = filtered.text.isEmpty() ? m_safety.safeFallbackMessage() : filtered.text;
    // Keep model wording free of em dashes (app-wide style): commas read
    // more naturally in chat and match the fixed template voice.
    const QString emDash = QString(QChar(0x2014));
    clean.replace(QStringLiteral(" ") + emDash + QStringLiteral(" "), QStringLiteral(", "));
    clean.replace(QChar(0x2014), QLatin1Char(','));
    clean.replace(QStringLiteral(", ."), QStringLiteral("."));
    clean.replace(QStringLiteral(",,"), QStringLiteral(","));
    if (m_pendingMoodReflectionId > 0) {
        // Journal reflection: preview only, saved later on explicit user
        // action (desktop MoodJournalWidget parity).
        m_pendingMoodReflectionId = 0;
        m_moodReflectionPreview = clean;
        m_moodReflectionCrisis = filtered.crisisDetected;
        m_moodReflectionBusy = false;
        emit dataChanged();
        return;
    }
    if (m_pendingReflectionId > 0) {
        const qint64 entryId = m_pendingReflectionId;
        m_pendingReflectionId = 0;
        m_db.setGratitudeReflection(entryId, clean);
        m_crisisAlert = filtered.crisisDetected;
        reload();
        return;
    }
    m_db.insertChat(QStringLiteral("assistant"), clean, QDateTime::currentMSecsSinceEpoch());
    m_crisisAlert = filtered.crisisDetected;
    m_chatMessages = m_db.fetchChat();
    emit dataChanged();
}

void AppController::onAiFailed(const QString &) {
    if (!ensureDb()) {
        return;
    }
    // Fail closed (like desktop emitFailClosed): never surface raw errors.
    if (m_pendingMoodReflectionId > 0) {
        m_pendingMoodReflectionId = 0;
        m_moodReflectionPreview = m_safety.safeFallbackMessage();
        m_moodReflectionCrisis = false;
        m_moodReflectionBusy = false;
        emit dataChanged();
        return;
    }
    if (m_pendingReflectionId > 0) {
        const qint64 entryId = m_pendingReflectionId;
        m_pendingReflectionId = 0;
        m_db.setGratitudeReflection(entryId, m_safety.safeFallbackMessage());
        reload();
        return;
    }
    m_db.insertChat(QStringLiteral("assistant"), m_safety.safeFallbackMessage(),
                    QDateTime::currentMSecsSinceEpoch());
    m_chatMessages = m_db.fetchChat();
    emit dataChanged();
}

void AppController::clearChat() {
    if (!ensureDb()) {
        return;
    }
    m_db.clearChat();
    m_safety.resetTurnWindow();
    m_crisisAlert = false;
    m_chatMessages.clear();
    emit dataChanged();
}

void AppController::dismissCrisisAlert() {
    m_crisisAlert = false;
    emit dataChanged();
}

// ---- Library (Internet Archive) ------------------------------------------

void AppController::searchLibrary(const QString &query, const QString &moodKey) {
    if (m_libraryReply) {
        m_libraryReply->abort();
        m_libraryReply->deleteLater();
        m_libraryReply = nullptr;
    }

    QString q = query.trimmed();
    if (q.isEmpty()) {
        static const QMap<QString, QString> kTerms = {
            {QStringLiteral("happy"), QStringLiteral("happiness joy")},
            {QStringLiteral("sad"), QStringLiteral("hope comfort poetry")},
            {QStringLiteral("angry"), QStringLiteral("calm anger management")},
            {QStringLiteral("tired"), QStringLiteral("sleep rest relaxation")},
            {QStringLiteral("anxious"), QStringLiteral("meditation mindfulness calm")},
            {QStringLiteral("calm"), QStringLiteral("calm meditation relaxation")},
            {QStringLiteral("grateful"), QStringLiteral("gratitude thankfulness")},
            {QStringLiteral("excited"), QStringLiteral("adventure inspiration")},
            {QStringLiteral("neutral"), QStringLiteral("philosophy mindfulness")},
            {QStringLiteral("bored"), QStringLiteral("curiosity learning")},
            {QStringLiteral("stressed"), QStringLiteral("stress relief relaxation meditation")},
            {QStringLiteral("lonely"), QStringLiteral("friendship connection hope")},
        };
        q = kTerms.value(moodKey, QStringLiteral("wellness mindfulness"));
    }

    QUrl url(QStringLiteral("https://archive.org/advancedsearch.php"));
    QUrlQuery uq;
    uq.addQueryItem(QStringLiteral("q"), q);
    uq.addQueryItem(QStringLiteral("fl[]"), QStringLiteral("identifier"));
    uq.addQueryItem(QStringLiteral("fl[]"), QStringLiteral("title"));
    uq.addQueryItem(QStringLiteral("fl[]"), QStringLiteral("description"));
    uq.addQueryItem(QStringLiteral("fl[]"), QStringLiteral("mediatype"));
    uq.addQueryItem(QStringLiteral("rows"), QStringLiteral("20"));
    uq.addQueryItem(QStringLiteral("page"), QStringLiteral("1"));
    uq.addQueryItem(QStringLiteral("output"), QStringLiteral("json"));
    url.setQuery(uq);

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("MoodboostAndroid/1.0 (archive.org library search)"));
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(20000);

    m_libraryBusy = true;
    m_libraryError.clear();
    emit dataChanged();

    m_libraryReply = m_net->get(request);
    connect(m_libraryReply, &QNetworkReply::finished, this, [this]() {
        QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
        if (reply) {
            onLibraryFinished(reply);
        }
    });
}

void AppController::onLibraryFinished(QNetworkReply *reply) {
    m_libraryBusy = false;
    m_libraryItems.clear();

    if (reply->error() != QNetworkReply::NoError) {
        qWarning() << "Library search failed:" << reply->error() << reply->errorString()
                   << reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // Aborted superseded requests also land here; only surface real errors.
        if (reply == m_libraryReply) {
            m_libraryError = QStringLiteral("Could not reach archive.org. Check your connection and try again.");
        }
    } else {
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        const QJsonArray docs = doc.object()
                                    .value(QStringLiteral("response"))
                                    .toObject()
                                    .value(QStringLiteral("docs"))
                                    .toArray();
        for (const QJsonValue &v : docs) {
            const QJsonObject o = v.toObject();
            const QString id = o.value(QStringLiteral("identifier")).toString();
            if (id.isEmpty()) {
                continue;
            }
            QString desc = o.value(QStringLiteral("description")).toString();
            if (desc.size() > 240) {
                desc = desc.left(240) + QStringLiteral("…");
            }
            m_libraryItems.append(QVariantMap{
                {QStringLiteral("id"), id},
                {QStringLiteral("title"), o.value(QStringLiteral("title")).toString()},
                {QStringLiteral("description"), desc},
                {QStringLiteral("mediaType"), o.value(QStringLiteral("mediatype")).toString()},
                {QStringLiteral("thumbnail"), QStringLiteral("https://archive.org/services/img/%1").arg(id)},
                {QStringLiteral("url"), QStringLiteral("https://archive.org/details/%1").arg(id)},
            });
        }
        if (m_libraryItems.isEmpty()) {
            m_libraryError = QStringLiteral("No results found. Try a different search.");
        }
    }

    if (reply == m_libraryReply) {
        m_libraryReply = nullptr;
    }
    reply->deleteLater();
    emit dataChanged();
}

void AppController::openUrl(const QString &url) {
    if (!url.isEmpty()) {
        QDesktopServices::openUrl(QUrl(url));
    }
}

// ---- Vault (desktop parity) ------------------------------------------------

void AppController::setVaultStatus(const QString &text) {
    m_vaultStatusText = text;
    emit dataChanged();
}

QVariantMap AppController::passphraseStrength(const QString &passphrase) {
    QString feedback;
    const int score = Vault::evaluatePassphraseStrength(passphrase, &feedback);
    return QVariantMap{
        {QStringLiteral("score"), score},
        {QStringLiteral("feedback"), feedback},
    };
}

int AppController::vaultBackoffRemaining() {
    return m_vault.remainingBackoffSeconds();
}

// Called after Vault create/unlock/import has opened m_db in place
// (desktop VaultService leaves its Database open the same way).
void AppController::onVaultOpen() {
    if (!m_db.isOpen()) {
        m_vault.lock();
        setVaultStatus(QStringLiteral("Could not open the vault database."));
        return;
    }
    m_vaultUnlocked = true;
    m_dbOk = true;
    const Vault::UiPrefs prefs = m_vault.readUiPrefs();
    if (prefs.theme == QLatin1String("dark")) {
        m_darkMode = true;
    } else if (prefs.theme == QLatin1String("light")) {
        m_darkMode = false;
    }
    m_displayName = m_db.setting(QStringLiteral("display_name"));
    reload();
    m_dailyAffirmation = deterministicAffirmation();
    emit dataChanged();
}

bool AppController::createVault(const QString &displayName, const QString &passphrase) {
    if (m_vaultBusy || m_vaultUnlocked) {
        return false;
    }
    if (passphrase.size() < 10) {
        setVaultStatus(QStringLiteral("Master passphrase must be at least 10 characters long."));
        return false;
    }
    // Move any legacy plain DB aside so the vault file can be created
    // at the same path; it is migrated in after first unlock.
    QString legacyPath;
    bool hasLegacy = false;
    if (m_legacyPending && QFileInfo::exists(m_legacyPlainPath)) {
        legacyPath = m_vault.databasePath() + QStringLiteral(".legacy-plain");
        QFile::remove(legacyPath);
        if (QFile::rename(m_legacyPlainPath, legacyPath)) {
            hasLegacy = true;
            for (const QString &suffix : {QStringLiteral("-wal"), QStringLiteral("-shm"), QStringLiteral("-journal")}) {
                QFile::rename(m_legacyPlainPath + suffix, legacyPath + suffix);
            }
        }
    }
    m_vaultBusy = true;
    setVaultStatus(QStringLiteral("Creating your encrypted vault. This can take a few seconds…"));
    const QString cleanName = displayName.trimmed();
    std::thread([this, passphrase, cleanName, legacyPath, hasLegacy]() {
        QByteArray key;
        QString err;
        const bool ok = m_vault.createVault(m_db, passphrase, cleanName, key, &err);
        QMetaObject::invokeMethod(this, [this, key, ok, err, legacyPath, hasLegacy]() mutable {
            m_vaultBusy = false;
            if (!ok) {
                if (hasLegacy) {
                    QFile::remove(m_vault.databasePath());
                    QFile::rename(legacyPath, m_vault.databasePath());
                    for (const QString &suffix : {QStringLiteral("-wal"), QStringLiteral("-shm"), QStringLiteral("-journal")}) {
                        QFile::rename(legacyPath + suffix, m_vault.databasePath() + suffix);
                    }
                    m_legacyPending = true;
                }
                key.fill('\0');
                setVaultStatus(err.isEmpty() ? QStringLiteral("Could not create the vault.") : err);
                return;
            }
            onVaultOpen();
            key.fill('\0');
            if (!m_vaultUnlocked) {
                return;
            }
            if (hasLegacy) {
                QString ierr;
                if (m_db.importPlainRowsFrom(legacyPath, &ierr)) {
                    QFile::remove(legacyPath);
                    QFile::remove(legacyPath + QStringLiteral("-wal"));
                    QFile::remove(legacyPath + QStringLiteral("-shm"));
                    QFile::remove(legacyPath + QStringLiteral("-journal"));
                    m_legacyPending = false;
                    reload();
                } else {
                    setVaultStatus(QStringLiteral("Vault created, but your previous local data could not be migrated: %1").arg(ierr));
                    return;
                }
            }
            setVaultStatus(m_displayName.isEmpty()
                               ? QStringLiteral("Vault created and unlocked.")
                               : QStringLiteral("Vault created. Welcome, %1.").arg(m_displayName));
        }, Qt::QueuedConnection);
    }).detach();
    return true;
}

bool AppController::unlockVault(const QString &passphrase) {
    if (m_vaultBusy || m_vaultUnlocked) {
        return false;
    }
    if (!m_vault.vaultExists()) {
        setVaultStatus(QStringLiteral("No vault found yet. Create one first."));
        return false;
    }
    const int rem = m_vault.remainingBackoffSeconds();
    if (rem > 0) {
        m_vaultBackoffSeconds = rem;
        m_backoffTimer.start();
        setVaultStatus(QStringLiteral("Too many failed attempts. Please wait %1 second(s) before trying again.").arg(rem));
        return false;
    }
    if (passphrase.isEmpty()) {
        setVaultStatus(QStringLiteral("Please enter your master password."));
        return false;
    }
    m_vaultBusy = true;
    setVaultStatus(QStringLiteral("Unlocking encrypted vault…"));
    std::thread([this, passphrase]() {
        QByteArray key;
        QString err;
        const bool ok = m_vault.unlock(m_db, passphrase, key, &err);
        QMetaObject::invokeMethod(this, [this, key, ok, err]() mutable {
            m_vaultBusy = false;
            if (!ok) {
                key.fill('\0');
                setVaultStatus(err.isEmpty() ? QStringLiteral("Incorrect passphrase") : err);
                const int rem2 = m_vault.remainingBackoffSeconds();
                if (rem2 > 0) {
                    m_vaultBackoffSeconds = rem2;
                    m_backoffTimer.start();
                    emit dataChanged();
                }
                return;
            }
            onVaultOpen();
            key.fill('\0');
            if (m_vaultUnlocked) {
                setVaultStatus(QString());
            }
        }, Qt::QueuedConnection);
    }).detach();
    return true;
}

void AppController::lockNow() {
    if (!m_vaultUnlocked) {
        return;
    }
    m_torChat->disconnectChat(); // ephemeral Tor chat never survives a lock
    m_ai->unloadModel();         // free the model (GBs of RAM) on lock, like desktop
    m_safety.resetTurnWindow();
    m_pendingReflectionId = 0;
    m_pendingMoodReflectionId = 0;
    m_moodReflectionPreview.clear();
    m_moodReflectionCrisis = false;
    m_moodReflectionBusy = false;
    m_db.close();
    m_vault.lock();
    m_vault.removeStaleSidecars();
    m_vaultUnlocked = false;
    m_dbOk = false;
    m_displayName.clear();
    m_vaultStatusText.clear();
    reload(); // guarded: clears all lists while locked
}

void AppController::setDisplayName(const QString &name) {
    if (!ensureDb()) {
        return;
    }
    const QString clean = name.trimmed();
    m_db.setSetting(QStringLiteral("display_name"), clean);
    m_displayName = clean;
    emit dataChanged();
}

bool AppController::changePassphrase(const QString &currentPassphrase, const QString &newPassphrase) {
    if (m_vaultBusy || !m_vaultUnlocked) {
        return false;
    }
    if (newPassphrase.size() < 10) {
        setVaultStatus(QStringLiteral("New passphrase must be at least 10 characters."));
        return false;
    }
    m_vaultBusy = true;
    setVaultStatus(QStringLiteral("Deriving new key…"));
    std::thread([this, currentPassphrase, newPassphrase]() {
        Vault::KdfParams params;
        QByteArray newKey;
        QString err;
        const bool ok = m_vault.prepareNewKey(currentPassphrase, newPassphrase, params, newKey, &err);
        QMetaObject::invokeMethod(this, [this, params, newKey, ok, err]() mutable {
            m_vaultBusy = false;
            if (!ok) {
                newKey.fill('\0');
                setVaultStatus(err);
                return;
            }
            QString applyErr;
            const bool applied = m_vault.applyNewKey(m_db, params, newKey, &applyErr);
            newKey.fill('\0');
            setVaultStatus(applied ? QStringLiteral("Passphrase changed. Use your new passphrase next time you unlock.")
                                   : applyErr);
        }, Qt::QueuedConnection);
    }).detach();
    return true;
}

bool AppController::exportVaultBackup(const QString &backupPassphrase) {
    if (!ensureDb()) {
        setVaultStatus(QStringLiteral("Unlock your vault first to export an encrypted backup."));
        return false;
    }
    if (backupPassphrase.size() < 10) {
        setVaultStatus(QStringLiteral("Backup passphrase must be at least 10 characters."));
        return false;
    }
    const QString dest = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
                         + QStringLiteral("/moodboost-backup.mbbackup");
    QString err;
    const bool ok = m_vault.exportBackup(m_db, dest, backupPassphrase, &err);
    if (ok) {
        // Also publish to the shared Download folder so the file is
        // visible to file managers and USB transfer, like on desktop.
        publishToPublicDownloads(QStringLiteral("moodboost-backup.mbbackup"), dest);
    }
    setVaultStatus(ok ? QStringLiteral("Encrypted backup saved to Downloads/moodboost-backup.mbbackup. Keep it safe, it needs its passphrase.")
                      : err);
    return ok;
}

bool AppController::importVaultBackup(const QString &backupPassphrase) {
    if (m_vaultBusy) {
        return false;
    }
    if (backupPassphrase.size() < 10) {
        setVaultStatus(QStringLiteral("Enter the backup passphrase (at least 10 characters)."));
        return false;
    }
    QString src = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
                  + QStringLiteral("/moodboost-backup.mbbackup");
    // Prefer a copy already in the shared Download folder (e.g. copied
    // from a PC over USB); fall back to the app-folder copy.
    const QString staged = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
                           + QStringLiteral("/moodboost-backup-import.mbbackup");
    if (copyFromPublicDownloads(QStringLiteral("moodboost-backup.mbbackup"), staged)) {
        src = staged;
    }
    if (!QFileInfo::exists(src)) {
        // No fixed-path copy visible to the app (scoped storage hides
        // files owned by other apps): fall back to the system file
        // picker, like desktop, so any .mbbackup can be chosen.
        if (launchBackupPicker(backupPassphrase)) {
            setVaultStatus(QStringLiteral("Choose your .mbbackup file…"));
            return true;
        }
        setVaultStatus(QStringLiteral("No moodboost-backup.mbbackup found in Downloads. Copy a backup there first."));
        return false;
    }
    startVaultImport(src, backupPassphrase);
    return true;
}

void AppController::startVaultImport(const QString &src, const QString &backupPassphrase) {
    m_vaultBusy = true;
    setVaultStatus(QStringLiteral("Verifying encrypted backup…"));
    if (m_vaultUnlocked) {
        std::thread([this, src, backupPassphrase]() {
            QString tmpRekeyed;
            QString err;
            const bool ok = m_vault.prepareImportRekeyed(src, backupPassphrase, tmpRekeyed, &err);
            QMetaObject::invokeMethod(this, [this, tmpRekeyed, ok, err]() {
                m_vaultBusy = false;
                if (!ok) {
                    setVaultStatus(err);
                    return;
                }
                QString applyErr;
                if (!m_vault.applyImportedDb(m_db, tmpRekeyed, &applyErr)) {
                    setVaultStatus(applyErr);
                    return;
                }
                m_displayName = m_db.setting(QStringLiteral("display_name"));
                reload();
                setVaultStatus(QStringLiteral("Encrypted backup imported."));
            }, Qt::QueuedConnection);
        }).detach();
    } else {
        std::thread([this, src, backupPassphrase]() {
            QByteArray key;
            QString err;
            const bool ok = m_vault.importBackupToVaultFile(m_db, src, backupPassphrase, key, &err);
            QMetaObject::invokeMethod(this, [this, key, ok, err]() mutable {
                m_vaultBusy = false;
                if (!ok) {
                    key.fill('\0');
                    setVaultStatus(err);
                    return;
                }
                onVaultOpen();
                key.fill('\0');
                if (m_vaultUnlocked) {
                    setVaultStatus(QStringLiteral("Vault restored and unlocked."));
                }
            }, Qt::QueuedConnection);
        }).detach();
    }
}

bool AppController::launchBackupPicker(const QString &passphrase) {
    m_pendingImportPassphrase = passphrase;
    QJniObject action = QJniObject::fromString(
        QStringLiteral("android.intent.action.OPEN_DOCUMENT"));
    QJniObject intent("android/content/Intent", "(Ljava/lang/String;)V", action.object());
    if (!intent.isValid()) {
        return false;
    }
    m_backupPickerActive = true;
    emit dataChanged();
    QJniObject category = QJniObject::fromString(
        QStringLiteral("android.intent.category.OPENABLE"));
    intent.callObjectMethod("addCategory",
                            "(Ljava/lang/String;)Landroid/content/Intent;",
                            category.object());
    QJniObject anyType = QJniObject::fromString(QStringLiteral("*/*"));
    intent.callObjectMethod("setType", "(Ljava/lang/String;)Landroid/content/Intent;",
                            anyType.object());
    QtAndroidPrivate::startActivity(
        intent, 4242,
        [this](int, int resultCode, const QJniObject &data) {
            onBackupPicked(resultCode, data);
        });
    return true;
}

void AppController::onBackupPicked(int resultCode, const QJniObject &data) {
    m_backupPickerActive = false;
    emit dataChanged();
    const QString passphrase = m_pendingImportPassphrase;
    m_pendingImportPassphrase.clear();
    // RESULT_OK is -1 on Android.
    if (resultCode != -1 || !data.isValid()) {
        setVaultStatus(QStringLiteral("Import cancelled."));
        return;
    }
    QJniObject uri = data.callObjectMethod("getData", "()Landroid/net/Uri;");
    if (!uri.isValid() || uri.object() == nullptr) {
        setVaultStatus(QStringLiteral("Import cancelled."));
        return;
    }
    QJniObject resolver = downloadsResolver();
    QJniObject stream = resolver.callObjectMethod(
        "openInputStream", "(Landroid/net/Uri;)Ljava/io/InputStream;", uri.object());
    if (!stream.isValid() || stream.object() == nullptr) {
        setVaultStatus(QStringLiteral("Could not open the chosen file."));
        return;
    }
    const QString staged = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
                           + QStringLiteral("/moodboost-backup-picked.mbbackup");
    QFile out(staged);
    if (!out.open(QIODevice::WriteOnly)) {
        stream.callMethod<void>("close", "()V");
        setVaultStatus(QStringLiteral("Could not read the chosen file."));
        return;
    }
    QJniEnvironment env;
    jbyteArray buf = env->NewByteArray(65536);
    bool ok = true;
    qint64 total = 0;
    while (true) {
        const jint n = stream.callMethod<jint>("read", "([B)I", buf);
        if (n < 0) {
            break;
        }
        if (n == 0) {
            continue;
        }
        QByteArray chunk(n, '\0');
        env->GetByteArrayRegion(buf, 0, n, reinterpret_cast<jbyte *>(chunk.data()));
        total += out.write(chunk);
        if (out.size() != total) {
            ok = false;
            break;
        }
    }
    env->DeleteLocalRef(buf);
    stream.callMethod<void>("close", "()V");
    out.close();
    if (!ok || total == 0) {
        setVaultStatus(QStringLiteral("Could not read the chosen file."));
        return;
    }
    startVaultImport(staged, passphrase);
}

bool AppController::openExistingFromDownloads() {
    if (m_vaultUnlocked) {
        setVaultStatus(QStringLiteral("A vault is already open."));
        return false;
    }
    const QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    const QString srcDb = downloads + QStringLiteral("/moodboost.db");
    const QString srcMeta = downloads + QStringLiteral("/vault.meta");
    if (!QFileInfo::exists(srcDb) || !QFileInfo::exists(srcMeta)) {
        setVaultStatus(QStringLiteral("No moodboost.db and vault.meta pair found in Downloads. Copy both files there first (keep them together)."));
        return false;
    }
    QDir().mkpath(m_vault.dataDirectory());
    QFile::remove(m_vault.databasePath());
    QFile::remove(m_vault.metaPath());
    if (!QFile::copy(srcDb, m_vault.databasePath()) || !QFile::copy(srcMeta, m_vault.metaPath())) {
        setVaultStatus(QStringLiteral("Could not copy the vault files into the app. Please try again."));
        return false;
    }
    m_legacyPending = false;
    m_vault.removeStaleSidecars();
    setVaultStatus(QStringLiteral("Vault files copied. Enter your passphrase to unlock."));
    emit dataChanged();
    return true;
}

void AppController::setDarkMode(bool dark) {
    m_darkMode = dark;
    Vault::UiPrefs prefs = m_vault.readUiPrefs();
    prefs.theme = dark ? QStringLiteral("dark") : QStringLiteral("light");
    if (m_vault.vaultExists()) {
        (void)m_vault.saveUiPrefs(prefs, nullptr);
    }
    if (ensureDb()) {
        m_db.setSetting(QStringLiteral("ui_dark"), dark ? QStringLiteral("1") : QStringLiteral("0"));
    }
    emit dataChanged();
}

void AppController::wipeAll() {
    if (m_vaultUnlocked && m_db.isOpen()) {
        m_db.clearAllData();
    }
    m_torChat->disconnectChat();
    m_ai->cancelGeneration();
    m_safety.resetTurnWindow();
    m_pendingReflectionId = 0;
    m_pendingMoodReflectionId = 0;
    m_lastMoodEntryId = 0;
    m_moodReflectionPreview.clear();
    m_moodReflectionCrisis = false;
    m_moodReflectionBusy = false;
    if (m_vaultUnlocked) {
        m_db.close();
        m_vault.lock();
        m_vaultUnlocked = false;
    }
    m_dbOk = false;
    QFile::remove(m_vault.databasePath());
    QFile::remove(m_vault.databasePath() + QStringLiteral("-wal"));
    QFile::remove(m_vault.databasePath() + QStringLiteral("-shm"));
    QFile::remove(m_vault.databasePath() + QStringLiteral("-journal"));
    QFile::remove(m_vault.metaPath());
    QFile::remove(QDir(m_vault.dataDirectory()).filePath(QStringLiteral("recent_vaults.json")));
    m_legacyPending = false;
    m_legacyPlainPath.clear();
    m_displayName.clear();
    m_darkMode = false;
    m_crisisAlert = false;
    m_libraryItems.clear();
    m_dailyAffirmation = deterministicAffirmation();
    setVaultStatus(QString());
    reload();
}

// ---- Misc ----------------------------------------------------------------

QString AppController::exportJson() {
    if (!ensureDb()) {
        return QStringLiteral("{}");
    }
    QJsonObject root;
    root.insert(QStringLiteral("app"), QStringLiteral("Moodboost Android export"));
    root.insert(QStringLiteral("exportedAt"), QDateTime::currentDateTime().toString(Qt::ISODate));
    root.insert(QStringLiteral("moods"), QJsonArray::fromVariantList(m_db.fetchMoods()));
    root.insert(QStringLiteral("tasks"), QJsonArray::fromVariantList(m_db.fetchTasks()));
    root.insert(QStringLiteral("gratitude"), QJsonArray::fromVariantList(m_db.fetchGratitude()));
    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented));
}

QString AppController::debugInfoText() const {
    // Desktop About > Debug Info tab (MainWindow::onOpenAboutDialog),
    // adapted to Android values.
    const Vault::UiPrefs prefs = m_vault.readUiPrefs();
    const QString cipherVer = Database::sqlCipherVersion();
    return QStringLiteral(
               "Moodboost Android %1\n"
               "Qt: %2 (Platform: %3)\n"
               "OS: %4 (%5)\n"
               "SQLCipher: %6\n"
               "Theme: %7 (Effective: %8)\n"
               "Text Scale: %9%\n"
               "Language: %10\n")
        .arg(QCoreApplication::applicationVersion(),
             QString::fromLatin1(qVersion()),
             QGuiApplication::platformName(),
             QSysInfo::prettyProductName(),
             QSysInfo::currentCpuArchitecture(),
             cipherVer.isEmpty() ? QStringLiteral("Unavailable") : cipherVer,
             prefs.theme,
             m_darkMode ? QStringLiteral("dark") : QStringLiteral("light"),
             QString::number(prefs.textScale),
             prefs.language);
}

bool AppController::copyText(const QString &text) {
    if (auto *clip = QGuiApplication::clipboard()) {
        clip->setText(text);
        return true;
    }
    return false;
}

namespace {

QString normalizedGameId(const QString &game) {
    // Desktop game_stats ids: 2048, snake, memory, tictactoe, minesweeper, tetris.
    return game == QStringLiteral("game2048") ? QStringLiteral("2048") : game;
}

} // namespace

int AppController::bestScoreFor(const QString &game, const QString &variant) {
    if (!ensureDb()) {
        return 0;
    }
    const QString id = normalizedGameId(game);
    int best = m_db.gameStat(id, variant).value(QStringLiteral("highScore")).toInt();
    if (variant.isEmpty()) {
        // Fall back to pre-vault best_* settings (best_snake, best_game2048).
        best = std::max(best, m_db.setting(QStringLiteral("best_") + game, QStringLiteral("0")).toInt());
        if (id != game) {
            best = std::max(best, m_db.setting(QStringLiteral("best_") + id, QStringLiteral("0")).toInt());
        }
    }
    return best;
}

int AppController::bestScore(const QString &game) {
    return bestScoreFor(game, QString());
}

void AppController::submitScoreFor(const QString &game, int score, const QString &variant) {
    if (!ensureDb()) {
        return;
    }
    const QString id = normalizedGameId(game);
    const int before = bestScoreFor(game, variant);
    m_db.recordGameScore(id, score, variant);
    if (variant.isEmpty() && score > before) {
        m_db.setSetting(QStringLiteral("best_") + game, QString::number(score));
    }
    if (id == QStringLiteral("snake")) {
        if (score >= 100) {
            unlockAchievementInternal(QStringLiteral("snake_100"));
        }
        if (score >= 500) {
            unlockAchievementInternal(QStringLiteral("snake_500"));
        }
    } else if (id == QStringLiteral("tetris") && score >= 1000) {
        unlockAchievementInternal(QStringLiteral("tetris_1000"));
    }
    ++m_gameStatsRevision;
    emit dataChanged(); // refresh "best" labels without a page rebuild
}

void AppController::submitScore(const QString &game, int score) {
    submitScoreFor(game, score, QString());
}

qint64 AppController::bestTimeMs(const QString &game, const QString &variant) {
    if (!ensureDb()) {
        return 0;
    }
    const QVariantMap rec = m_db.gameStat(normalizedGameId(game), variant);
    return rec.value(QStringLiteral("hasBestTime")).toBool()
               ? rec.value(QStringLiteral("bestTimeMs")).toLongLong()
               : 0;
}

void AppController::submitTime(const QString &game, qint64 elapsedMs, const QString &variant) {
    if (!ensureDb() || elapsedMs < 0) {
        return;
    }
    m_db.recordGameTime(normalizedGameId(game), elapsedMs, variant);
    ++m_gameStatsRevision;
    emit dataChanged();
}

QVariantMap AppController::matchRecord(const QString &game, const QString &variant) {
    if (!ensureDb()) {
        return QVariantMap{
            {QStringLiteral("wins"), 0},
            {QStringLiteral("losses"), 0},
            {QStringLiteral("draws"), 0},
            {QStringLiteral("highScore"), 0},
            {QStringLiteral("bestTimeMs"), 0},
            {QStringLiteral("hasBestTime"), false},
        };
    }
    return m_db.gameStat(normalizedGameId(game), variant);
}

void AppController::recordOutcome(const QString &game, int outcome, const QString &variant) {
    if (!ensureDb()) {
        return;
    }
    m_db.recordGameOutcome(normalizedGameId(game), outcome, variant);
    ++m_gameStatsRevision;
    emit dataChanged();
}

bool AppController::unlockAchievement(const QString &achievementId) {
    const bool unlocked = unlockAchievementInternal(achievementId);
    if (unlocked) {
        ++m_gameStatsRevision;
        emit dataChanged();
    }
    return unlocked;
}

bool AppController::isAchievementUnlocked(const QString &achievementId) {
    if (!m_vaultUnlocked || !m_db.isOpen()) {
        return false;
    }
    return m_db.isAchievementUnlocked(achievementId);
}

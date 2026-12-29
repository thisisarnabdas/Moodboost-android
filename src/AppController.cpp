// SPDX-License-Identifier: GPL-3.0-or-later
#include "AppController.h"

#include "vault/core/CryptoUtils.h"
#include "vault/core/JweVault.h"
#include "vault/core/SecureBuffer.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDate>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QStandardPaths>
#include <QStyleHints>
#include <thread>
#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>
#endif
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
#ifdef Q_OS_ANDROID
#include <QtCore/private/qandroidextras_p.h>
#endif
#include <QSysInfo>
#include <QTimeZone>
#include <QUrlQuery>
#include <algorithm>
#include <cstdint>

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

// QML hands passphrases over as QString; move the bytes into scrubbing
// memory (and clear the QString copy) before any vault call, exactly
// like the desktop PassphraseField -> SecureByteBuffer handoff.
moodboost::SecureByteBuffer securePassphrase(QString passphrase) {
    return moodboost::secureFromQStringAndClear(passphrase);
}

// Repository record -> QML QVariantMap shapes. These are byte-for-byte
// the map keys the previous data layer produced, so QML is untouched.
QVariantMap moodToMap(const moodboost::MoodEntry &e) {
    const QDateTime local = e.localDateTime();
    return QVariantMap{
        {QStringLiteral("id"), e.id},
        {QStringLiteral("moodKey"), e.moodKey},
        {QStringLiteral("valence"), e.valence},
        {QStringLiteral("reflection"), e.reflection},
        {QStringLiteral("note"), e.note},
        {QStringLiteral("createdAt"), e.createdAt},
        {QStringLiteral("tzOffsetMin"), e.tzOffsetMin},
        {QStringLiteral("dateLabel"), local.toString(QStringLiteral("dd MMM yyyy"))},
        {QStringLiteral("timeLabel"), local.toString(QStringLiteral("hh:mm"))},
        {QStringLiteral("isoDate"), local.date().toString(Qt::ISODate)},
    };
}

QVariantMap taskToMap(const moodboost::TaskItem &t) {
    QVariantMap m{
        {QStringLiteral("id"), t.id},
        {QStringLiteral("title"), t.title},
        {QStringLiteral("notes"), t.notes},
        {QStringLiteral("dueDate"), t.dueDate},
        {QStringLiteral("priority"), t.priority},
        {QStringLiteral("tags"), t.tags},
        {QStringLiteral("isCompleted"), t.isCompleted},
        {QStringLiteral("sortOrder"), t.sortOrder},
        {QStringLiteral("createdAt"), t.createdAt},
        {QStringLiteral("updatedAt"), t.updatedAt},
    };
    m.insert(QStringLiteral("completedAt"),
             t.completedAt.has_value() ? QVariant::fromValue(*t.completedAt) : QVariant());
    return m;
}

QVariantMap gratitudeToMap(const moodboost::GratitudeEntry &e) {
    const QDateTime local = moodboost::utcMsToLocalDateTime(e.createdAt, e.tzOffsetMin);
    return QVariantMap{
        {QStringLiteral("id"), e.id},
        {QStringLiteral("prompt"), e.prompt},
        {QStringLiteral("response"), e.response},
        {QStringLiteral("reflection"), e.reflection},
        {QStringLiteral("durationSec"), e.durationSec},
        {QStringLiteral("createdAt"), e.createdAt},
        {QStringLiteral("tzOffsetMin"), e.tzOffsetMin},
        {QStringLiteral("dateLabel"), local.toString(QStringLiteral("dd MMM yyyy"))},
    };
}

QVariantMap cachedToMap(const moodboost::CachedContentItem &item) {
    QVariantMap m{
        {QStringLiteral("id"), item.identifier},
        {QStringLiteral("identifier"), item.identifier},
        {QStringLiteral("title"), item.title},
        {QStringLiteral("description"), item.description},
        {QStringLiteral("mediaType"), item.mediaType},
        {QStringLiteral("category"), item.category},
        {QStringLiteral("mediaUrl"), item.mediaUrl},
        {QStringLiteral("url"), item.mediaUrl},
        {QStringLiteral("licenseUrl"), item.licenseUrl},
        {QStringLiteral("isFavorite"), item.isFavorite},
        {QStringLiteral("cachedAt"), item.cachedAt},
        {QStringLiteral("thumbnail"),
         QStringLiteral("https://archive.org/services/img/%1").arg(item.identifier)},
    };
    m.insert(QStringLiteral("runtimeSec"),
             item.runtimeSec.has_value() ? QVariant(*item.runtimeSec) : QVariant());
    m.insert(QStringLiteral("expiresAt"),
             item.expiresAt.has_value() ? QVariant::fromValue(*item.expiresAt) : QVariant());
    if (m.value(QStringLiteral("url")).toString().isEmpty()) {
        m.insert(QStringLiteral("url"),
                 QStringLiteral("https://archive.org/details/%1").arg(item.identifier));
    }
    return m;
}

moodboost::CachedContentItem cachedFromMap(const QVariantMap &item) {
    moodboost::CachedContentItem out;
    out.identifier = item.value(QStringLiteral("identifier"),
                                item.value(QStringLiteral("id"))).toString().trimmed();
    out.title = item.value(QStringLiteral("title")).toString();
    out.description = item.value(QStringLiteral("description")).toString();
    out.mediaType = item.value(QStringLiteral("mediaType")).toString();
    out.category = item.value(QStringLiteral("category")).toString();
    out.mediaUrl = item.value(QStringLiteral("mediaUrl")).toString();
    if (out.mediaUrl.isEmpty()) {
        out.mediaUrl = item.value(QStringLiteral("url")).toString();
    }
    const QVariant runtime = item.value(QStringLiteral("runtimeSec"));
    if (runtime.isValid() && runtime.toInt() > 0) {
        out.runtimeSec = runtime.toInt();
    }
    out.licenseUrl = item.value(QStringLiteral("licenseUrl")).toString();
    out.isFavorite = item.value(QStringLiteral("isFavorite")).toBool();
    out.cachedAt = item.value(QStringLiteral("cachedAt")).toLongLong();
    return out;
}

QVariantMap feedbackToMap(const moodboost::FeedbackEntry &e) {
    return QVariantMap{
        {QStringLiteral("id"), e.id},
        {QStringLiteral("type"), e.type},
        {QStringLiteral("rating"), e.rating},
        {QStringLiteral("message"), e.message},
        {QStringLiteral("createdAt"), e.createdAt},
    };
}

QVariantMap gameStatToMap(const moodboost::GameStatRecord &rec) {
    QVariantMap m{
        {QStringLiteral("gameId"), rec.gameId},
        {QStringLiteral("variant"), rec.variant},
        {QStringLiteral("highScore"), rec.highScore},
        {QStringLiteral("bestTimeMs"), rec.bestTimeMs.value_or(0)},
        {QStringLiteral("hasBestTime"), rec.bestTimeMs.has_value()},
        {QStringLiteral("wins"), rec.wins},
        {QStringLiteral("losses"), rec.losses},
        {QStringLiteral("draws"), rec.draws},
        {QStringLiteral("updatedAt"), rec.updatedAt},
    };
    return m;
}

// Best-effort random overwrite + removal (erase path; mirrors the
// desktop VaultService secure-wipe file handling).
void overwriteAndRemove(const QString &path) {
    if (!QFileInfo::exists(path)) {
        return;
    }
    QFile file(path);
    if (file.open(QIODevice::ReadWrite)) {
        const qint64 size = file.size();
        file.seek(0);
        QByteArray chunk(32768, Qt::Uninitialized);
        qint64 remaining = size;
        while (remaining > 0) {
            const qint64 n = std::min<qint64>(remaining, chunk.size());
            moodboost::CryptoUtils::fillRandomBytes(
                reinterpret_cast<std::uint8_t *>(chunk.data()),
                static_cast<std::size_t>(n));
            if (file.write(chunk.constData(), n) <= 0) {
                break;
            }
            remaining -= n;
        }
        file.flush();
        file.close();
        moodboost::scrubMemory(chunk.data(), static_cast<std::size_t>(chunk.size()));
    }
    QFile::remove(path);
}

#ifdef Q_OS_ANDROID
// ---- Public Downloads via MediaStore -------------------------------------
// The app-specific Download folder is invisible to most file managers and
// awkward over USB. Publishing the .jwe backup through MediaStore puts a
// real moodboost-backup.jwe in the shared Download folder, where a
// PC copy on the phone is also found on import. Both directions fall
// back to the app-specific folder when MediaStore is unavailable.

QJniObject downloadsResolver() {
    // Public Qt 6.2+ native interface (replaces the hidden
    // android/app/ActivityThread.currentApplication() reflection).
    const QJniObject ctx = QNativeInterface::QAndroidApplication::context();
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

bool publishToPublicDownloads(const QString &fileName, const QString &srcPath,
                              const QString &mimeType = QStringLiteral("application/octet-stream")) {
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
            putString("mime_type", mimeType);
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

// ---- Reminder notifications (Java: io.moodboost.android.ReminderReceiver)
// All scheduling/posting logic lives in the Java receiver (channel,
// inexact allow-while-idle alarm, self re-arm from intent extras);
// native code only checks/requests the runtime permission and hands
// over generic text + time-of-day. Nothing here logs content.

constexpr const char *kReminderReceiverClass = "io/moodboost/android/ReminderReceiver";
constexpr const char *kPostNotificationsPermission = "android.permission.POST_NOTIFICATIONS";

// "granted"|"denied"|"notDetermined" for the current OS state.
// Below API 33 there is no runtime permission: granted unless the
// user disabled app notifications in system settings.
QString computeNotificationPermissionState(bool requestedBefore) {
    const QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid()) {
        return QStringLiteral("unsupported");
    }
    if (QNativeInterface::QAndroidApplication::sdkVersion() >= 33) {
        const QJniObject permission = QJniObject::fromString(
            QString::fromLatin1(kPostNotificationsPermission));
        const jint result = ctx.callMethod<jint>(
            "checkSelfPermission", "(Ljava/lang/String;)I", permission.object());
        if (result != 0) { // PackageManager.PERMISSION_GRANTED
            // Rationale=true: asked once, refused, may ask again.
            // Rationale=false: never asked OR permanently denied;
            // only the persisted requested flag separates the two.
            const bool rationale = QNativeInterface::QAndroidApplication::isActivityContext()
                && ctx.callMethod<jboolean>("shouldShowRequestPermissionRationale",
                                            "(Ljava/lang/String;)Z", permission.object());
            return (rationale || requestedBefore) ? QStringLiteral("denied")
                                                  : QStringLiteral("notDetermined");
        }
    }
    // Permission held (or pre-33): the system app-notification toggle
    // can still block posting, which the UI should show as denied.
    const QJniObject serviceName = QJniObject::fromString(QStringLiteral("notification"));
    const QJniObject manager = ctx.callObjectMethod(
        "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;", serviceName.object());
    const bool enabled = manager.isValid()
        && manager.callMethod<jboolean>("areNotificationsEnabled", "()Z");
    return enabled ? QStringLiteral("granted") : QStringLiteral("denied");
}

void callReminderSchedule(int hour, int minute, const QString &title,
                          const QString &body, const QString &channelName) {
    const QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid()) {
        return;
    }
    QJniObject::callStaticMethod<void>(
        kReminderReceiverClass, "schedule",
        "(Landroid/content/Context;IILjava/lang/String;Ljava/lang/String;"
        "Ljava/lang/String;)V",
        ctx.object(), hour, minute, QJniObject::fromString(title).object(),
        QJniObject::fromString(body).object(),
        QJniObject::fromString(channelName).object());
}

void callReminderCancel() {
    const QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid()) {
        return;
    }
    QJniObject::callStaticMethod<void>(kReminderReceiverClass, "cancel",
                                       "(Landroid/content/Context;)V", ctx.object());
}

void callReminderCancelNotification() {
    const QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid()) {
        return;
    }
    QJniObject::callStaticMethod<void>(kReminderReceiverClass, "cancelNotification",
                                       "(Landroid/content/Context;)V", ctx.object());
}

void callReminderShowNotification(const QString &title, const QString &body,
                                  const QString &channelName) {
    const QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid()) {
        return;
    }
    QJniObject::callStaticMethod<void>(
        kReminderReceiverClass, "showNotification",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;"
        "Ljava/lang/String;)V",
        ctx.object(), QJniObject::fromString(title).object(),
        QJniObject::fromString(body).object(),
        QJniObject::fromString(channelName).object());
}
#else // !Q_OS_ANDROID
// Host stubs: no MediaStore Downloads, no notifications. Callers
// already treat false as "could not publish" and fall back.
bool publishToPublicDownloads(const QString &, const QString &,
                              const QString & = QStringLiteral("application/octet-stream")) {
    return false;
}
bool copyFromPublicDownloads(const QString &, const QString &) {
    return false;
}
#endif // Q_OS_ANDROID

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

bool AppController::unlockAchievementInternal(const QString &achievementId) {
    if (!ensureUnlocked() || achievementId.isEmpty()) {
        return false;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!m_achievementRepo.unlock(achievementId, now)) {
        return false;
    }
    const moodboost::AchievementDefinition def =
        moodboost::AchievementRepository::definitionFor(achievementId);
    QVariantMap rec;
    rec.insert(QStringLiteral("achievementId"), achievementId);
    rec.insert(QStringLiteral("id"), achievementId);
    rec.insert(QStringLiteral("title"), def.title);
    rec.insert(QStringLiteral("description"), def.description);
    rec.insert(QStringLiteral("emoji"), def.badgeEmoji);
    rec.insert(QStringLiteral("unlockedAt"), now);
    rec.insert(QStringLiteral("dateLabel"),
               QDateTime::fromMSecsSinceEpoch(now).toString(QStringLiteral("yyyy-MM-dd")));
    m_achievements.prepend(rec);
    return true;
}

void AppController::refreshAchievements() {
    m_achievements.clear();
    if (!m_vaultUnlocked || !m_vaultService.store().isOpen()) {
        return;
    }
    for (const moodboost::AchievementRecord &stored : m_achievementRepo.fetchUnlockedDesc()) {
        const moodboost::AchievementDefinition def =
            moodboost::AchievementRepository::definitionFor(stored.achievementId);
        QVariantMap rec;
        rec.insert(QStringLiteral("achievementId"), stored.achievementId);
        rec.insert(QStringLiteral("id"), stored.achievementId);
        rec.insert(QStringLiteral("title"), def.title);
        rec.insert(QStringLiteral("description"), def.description);
        rec.insert(QStringLiteral("emoji"), def.badgeEmoji);
        rec.insert(QStringLiteral("unlockedAt"), stored.unlockedAt);
        rec.insert(QStringLiteral("dateLabel"),
                   stored.unlockedAt > 0
                       ? QDateTime::fromMSecsSinceEpoch(stored.unlockedAt)
                             .toString(QStringLiteral("yyyy-MM-dd"))
                       : QString());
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
    : QObject(parent)
    , m_moodRepo(m_vaultService.store())
    , m_taskRepo(m_vaultService.store())
    , m_gratitudeRepo(m_vaultService.store())
    , m_gameStatsRepo(m_vaultService.store())
    , m_achievementRepo(m_vaultService.store())
    , m_contentRepo(m_vaultService.store())
    , m_feedbackRepo(m_vaultService.store())
    , m_settingsRepo(m_vaultService.store()) {
    // Lazy init (cheap-Android startup): TorChat, AiCompanion (which
    // starts a worker thread) and QNetworkAccessManager are created
    // on first use via ensureTorChat()/ensureAi()/searchLibrary(),
    // not here. Library/feedback/settings load on vault unlock.
    if (QGuiApplication *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        m_baseFontPointSize = app->font().pointSizeF();
        if (m_baseFontPointSize <= 0) {
            m_baseFontPointSize = 14.0;
        }
        if (QStyleHints *hints = app->styleHints()) {
            connect(hints, &QStyleHints::colorSchemeChanged, this, [this]() {
                if (m_themeMode == QLatin1String("system") && !m_darkOverrideSet) {
                    m_darkMode = systemDark();
                    emit dataChanged();
                }
            });
        }
    }
    // Desktop ReminderService poller: 60 s, very coarse so Android
    // can coalesce wakeups. Started on unlock, stopped on lock.
    m_reminderTimer.setTimerType(Qt::VeryCoarseTimer);
    m_reminderTimer.setInterval(60 * 1000);
    connect(&m_reminderTimer, &QTimer::timeout, this, [this]() { checkReminderNow(); });
    m_idleLockTimer.setSingleShot(true);
    connect(&m_idleLockTimer, &QTimer::timeout, this, [this]() {
        if (m_vaultUnlocked && !m_backupPickerActive) {
            lockNow();
        }
    });
    // Notification permission result refresh: there is no activity
    // result callback for a raw Activity.requestPermissions() call
    // (QtActivity forwards results only to Qt's own pending
    // requests), so re-check the OS state whenever the app becomes
    // active again (permission dialog dismissed, return from system
    // settings) and poll briefly after a request as a belt-and-braces
    // path for grant-while-dialog-visible. State is also refreshed
    // on unlock (refreshParityState) and before reminder toggles.
    if (QGuiApplication *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        connect(app, &QGuiApplication::applicationStateChanged, this,
                [this](Qt::ApplicationState state) {
                    if (state == Qt::ApplicationActive) {
                        settleNotificationPermissionRequest();
                        refreshNotificationPermissionState();
                    }
                });
    }
    m_notificationPermissionPollTimer.setInterval(1000);
    m_notificationPermissionPollTimer.setTimerType(Qt::CoarseTimer);
    connect(&m_notificationPermissionPollTimer, &QTimer::timeout, this, [this]() {
        ++m_notificationPermissionPollTicks;
        refreshNotificationPermissionState();
        if (m_notificationPermissionState == QLatin1String("granted")) {
            settleNotificationPermissionRequest();
            m_notificationPermissionPollTimer.stop();
        } else if (m_notificationPermissionPollTicks >= 60) {
            // Dialog still open (or request never surfaced): stop
            // polling; the applicationStateChanged path above still
            // settles the request when the user returns.
            m_notificationPermissionPollTimer.stop();
        }
    });
    refreshNotificationPermissionState();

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

    // Vault state: no vault access until unlock/create. Theme comes
    // from the JWE protected-header UI prefs (desktop parity). There
    // is no migration from older vault formats: a first launch with
    // no moodboost.jwe goes through fresh setup.
    applyUiPrefs(); // theme (incl. system), language, text scale
    m_backoffTimer.setInterval(1000);
    connect(&m_backoffTimer, &QTimer::timeout, this, [this]() {
        const int rem = m_vaultService.remainingBackoffSeconds();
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

bool AppController::ensureUnlocked() {
    m_storeOk = m_vaultUnlocked && m_vaultService.isUnlocked();
    return m_storeOk;
}

TorChat *AppController::ensureTorChat() const {
    if (!m_torChat) {
        auto *self = const_cast<AppController *>(this);
        m_torChat = new TorChat(self);
        if (m_vaultUnlocked && m_vaultService.isUnlocked()) {
            // Persist mute/block/draft/Tor settings in the vault
            // (desktop keys) once unlocked; unwired on lock.
            m_torChat->setSettingsAccessors(
                [self](const QString &k, const QString &f) {
                    return self->m_settingsRepo.getString(k, f);
                },
                [self](const QString &k, const QString &v) {
                    self->m_settingsRepo.setString(k, v);
                    return self->m_vaultService.isUnlocked();
                });
        }
    }
    return m_torChat;
}

AiCompanion *AppController::ensureAi() const {
    if (!m_ai) {
        m_ai = new AiCompanion(const_cast<AppController *>(this));
        connect(m_ai, &AiCompanion::generationFinished, this, &AppController::onAiFinished);
        connect(m_ai, &AiCompanion::generationFailed, this, &AppController::onAiFailed);
    }
    return m_ai;
}

QObject *AppController::torChat() const { return ensureTorChat(); }
QObject *AppController::aiCompanion() const { return ensureAi(); }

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
                {QStringLiteral("code"), c.value(QStringLiteral("code")).toString()},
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
    const bool useBn = m_languageCode == QLatin1String("bn")
                       || (m_languageCode != QLatin1String("es")
                           && QLocale::system().language() == QLocale::Bengali);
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
    if (!m_vaultUnlocked || !m_vaultService.isUnlocked()) {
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
        m_libraryFavorites.clear();
        m_libraryHistory.clear();
        m_libraryCache.clear();
        m_feedbackEntries.clear();
        m_reminderDue = false;
        m_reminderMessage.clear();
        m_bestScoreCache.clear();
        m_parityStale = true;
        m_reminderTimer.stop();
        m_idleLockTimer.stop();
        if (QCoreApplication *app = QCoreApplication::instance()) {
            app->removeEventFilter(this);
        }
        m_storeOk = false;
        emit dataChanged();
        return;
    }
    m_storeOk = true;

    // Enrich mood rows with label/emoji for QML.
    m_moodEntries.clear();
    for (const moodboost::MoodEntry &entry : m_moodRepo.fetchAll()) {
        m_moodEntries.append(moodToMap(entry));
    }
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

    m_tasks.clear();
    for (const moodboost::TaskItem &task : m_taskRepo.fetchAll()) {
        m_tasks.append(taskToMap(task));
    }
    m_gratitudeEntries.clear();
    for (const moodboost::GratitudeEntry &entry : m_gratitudeRepo.fetchAll(100)) {
        m_gratitudeEntries.append(gratitudeToMap(entry));
    }
    // Companion chat is session-only: reload() never touches
    // m_chatMessages while unlocked, and the locked branch above
    // clears it. Nothing is read from or written to the vault.
    if (m_parityStale) {
        refreshParityState();
        m_parityStale = false;
    }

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
    if (!ensureUnlocked() || moodKey.isEmpty()) {
        return false;
    }
    moodboost::MoodEntry entry;
    entry.moodKey = moodKey;
    entry.valence = valenceForMood(moodKey);
    entry.note = note.trimmed();
    entry.createdAt = QDateTime::currentMSecsSinceEpoch();
    entry.tzOffsetMin = tzOffsetMinutesNow();
    const qint64 id = m_moodRepo.insert(entry);
    const bool ok = id > 0;
    if (ok) {
        // Desktop MoodJournalWidget::onSaveEntry: remember the just-logged
        // entry (the Reflect button acts on it) and hide any old reflection.
        m_lastMoodEntryId = id;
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
    if (!ensureUnlocked() || id <= 0 || moodKey.isEmpty()) {
        return false;
    }
    // Desktop edit dialog: new mood key + valence from its definition.
    const bool ok = m_moodRepo.update(id, moodKey, valenceForMood(moodKey), note.trimmed());
    if (ok) {
        reload();
    }
    return ok;
}

bool AppController::deleteMood(qint64 id) {
    if (!ensureUnlocked()) {
        return false;
    }
    const bool ok = m_moodRepo.remove(id);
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
    if (entryId <= 0 || trimmed.isEmpty() || !ensureUnlocked() || aiExplicitlyDisabled()
        || m_moodReflectionBusy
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
    AiCompanion *ai = ensureAi();
    if (ai->isReady()) {
        QString sys = ai->activeUseNoThink() ? QStringLiteral("/no_think\n") : QString();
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
        if (ai->generateChat(prompt, 150)) {
            return true; // preview lands via onAiFinished()
        }
        m_pendingMoodReflectionId = 0;
        m_moodReflectionBusy = false;
    }
    return finishWith(m_safety.resourceLimitedResponse(QStringLiteral("en")), false);
}

bool AppController::saveMoodReflection(qint64 entryId, const QString &text) {
    if (!ensureUnlocked() || entryId <= 0 || text.trimmed().isEmpty()) {
        return false;
    }
    // Desktop MoodJournalWidget::onSaveReflectionClicked.
    const bool ok = m_moodRepo.saveReflection(entryId, text.trimmed());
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
    if (!ensureUnlocked() || title.trimmed().isEmpty()) {
        return false;
    }
    moodboost::TaskItem task;
    task.title = title.trimmed();
    task.dueDate = dueDateIso.trimmed();
    task.priority = qBound(0, priority, 2);
    const bool ok = m_taskRepo.insert(task) > 0;
    if (ok) {
        reload();
    }
    return ok;
}

bool AppController::addTaskFull(const QString &title, const QString &notes, const QString &dueDateIso,
                                int priority, const QString &tags, bool completed) {
    if (!ensureUnlocked() || title.trimmed().isEmpty()) {
        return false;
    }
    moodboost::TaskItem task;
    task.title = title.trimmed();
    task.notes = notes.trimmed();
    task.dueDate = dueDateIso.trimmed();
    task.priority = qBound(0, priority, 2);
    task.tags = normalizeTaskTags(tags);
    task.isCompleted = completed;
    const bool ok = m_taskRepo.insert(task) > 0;
    if (ok) {
        reload();
    }
    return ok;
}

bool AppController::updateTask(qint64 id, const QString &title, const QString &notes,
                               const QString &dueDateIso, int priority, const QString &tags,
                               bool completed) {
    if (!ensureUnlocked() || id <= 0 || title.trimmed().isEmpty()) {
        return false;
    }
    // Preserve the stored completedAt when a completed task stays
    // completed (desktop TaskRepository::update semantics).
    moodboost::TaskItem task = m_taskRepo.findById(id).value_or(moodboost::TaskItem{});
    task.id = id;
    task.title = title.trimmed();
    task.notes = notes.trimmed();
    task.dueDate = dueDateIso.trimmed();
    task.priority = qBound(0, priority, 2);
    task.tags = normalizeTaskTags(tags);
    task.isCompleted = completed;
    const bool ok = m_taskRepo.update(task);
    if (ok) {
        reload();
    }
    return ok;
}

bool AppController::reorderTasks(const QVariantList &orderedIds) {
    if (!ensureUnlocked() || orderedIds.isEmpty()) {
        return false;
    }
    QVector<qint64> ids;
    ids.reserve(orderedIds.size());
    for (const QVariant &v : orderedIds) {
        ids.append(v.toLongLong());
    }
    const bool ok = m_taskRepo.updateSortOrders(ids);
    if (ok) {
        reload();
    }
    return ok;
}

bool AppController::toggleTask(qint64 id, bool completed) {
    if (!ensureUnlocked()) {
        return false;
    }
    const bool ok = m_taskRepo.setCompleted(id, completed);
    if (ok) {
        reload();
    }
    return ok;
}

bool AppController::deleteTask(qint64 id) {
    if (!ensureUnlocked()) {
        return false;
    }
    const bool ok = m_taskRepo.remove(id);
    if (ok) {
        reload();
    }
    return ok;
}

// ---- Gratitude / affirmations --------------------------------------------

bool AppController::addGratitude(const QString &response) {
    if (!ensureUnlocked() || response.trimmed().isEmpty()) {
        return false;
    }
    moodboost::GratitudeEntry entry;
    entry.prompt = m_gratitudePrompt;
    entry.response = response.trimmed();
    entry.createdAt = QDateTime::currentMSecsSinceEpoch();
    entry.tzOffsetMin = tzOffsetMinutesNow();
    const bool ok = m_gratitudeRepo.insert(entry) > 0;
    if (ok) {
        reload();
    }
    return ok;
}

bool AppController::reflectGratitude(qint64 entryId, const QString &text) {
    const QString trimmed = text.trimmed();
    if (entryId <= 0 || trimmed.isEmpty() || !ensureUnlocked() || aiExplicitlyDisabled()
        || (m_ai && m_ai->busy())) {
        return false;
    }
    // Same deterministic pipeline as chat (desktop requestReflection):
    // crisis -> injection -> advice templates -> supportive -> language
    // gate, all before any model use and without a model-readiness gate.
    auto finishWith = [this, entryId](const QString &reply, bool crisis) {
        m_gratitudeRepo.saveReflection(entryId, reply);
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
    AiCompanion *ai = ensureAi();
    if (ai->isReady()) {
        QString sys = ai->activeUseNoThink() ? QStringLiteral("/no_think\n") : QString();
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
        if (ai->generateChat(prompt, 150)) {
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
    // Desktop ai_enabled gate: false (explicit or absent) disables
    // the companion.
    if (trimmed.isEmpty() || !ensureUnlocked() || aiExplicitlyDisabled()
        || (m_ai && m_ai->busy())) {
        return {};
    }
    const QVariantList historyBefore = m_chatMessages; // prior turns (prompt)
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    appendChat(QStringLiteral("user"), trimmed, now);

    // Deterministic safety pipeline (ported from desktop AIService):
    // crisis -> injection -> advice templates -> supportive -> language
    // gate. Fixed texts come from SafetyFilter; the LLM is skipped on
    // every one of these paths, with or without a downloaded model.
    auto finishWith = [this, now](const QString &reply, bool crisis) {
        appendChat(QStringLiteral("assistant"), reply, now + 1);
        m_crisisAlert = crisis;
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
    AiCompanion *ai = ensureAi();
    if (ai->isReady()) {
        QString moodLabelValue;
        for (const MoodDef &d : moodDefs()) {
            if (d.key == m_todayMoodKey) {
                moodLabelValue = d.label;
                break;
            }
        }
        QString system = ai->activeUseNoThink() ? QStringLiteral("/no_think\n") : QString();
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
        emit dataChanged();
        if (ai->generateChat(prompt, 400)) {
            return QString(); // buffered reply arrives via onAiFinished()
        }
    }

    return finishWith(m_safety.resourceLimitedResponse(QStringLiteral("en")), false);
}

void AppController::onAiFinished(const QString &text) {
    if (!ensureUnlocked()) {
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
        m_gratitudeRepo.saveReflection(entryId, clean);
        m_crisisAlert = filtered.crisisDetected;
        reload();
        return;
    }
    appendChat(QStringLiteral("assistant"), clean, QDateTime::currentMSecsSinceEpoch());
    m_crisisAlert = filtered.crisisDetected;
    emit dataChanged();
}

void AppController::onAiFailed(const QString &) {
    if (!ensureUnlocked()) {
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
        m_gratitudeRepo.saveReflection(entryId, m_safety.safeFallbackMessage());
        reload();
        return;
    }
    appendChat(QStringLiteral("assistant"), m_safety.safeFallbackMessage(),
               QDateTime::currentMSecsSinceEpoch());
    emit dataChanged();
}

void AppController::clearChat() {
    // Session-only history: clearing is purely in-memory.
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
    if (ensureUnlocked() && !m_onlineContentEnabled) {
        // Desktop online_content_enabled=false: no network, serve the
        // offline cache instead.
        loadLibraryOffline();
        m_libraryError = QStringLiteral("Online content is turned off. Showing your saved library.");
        emit dataChanged();
        return;
    }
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

    if (!m_net) {
        m_net = new QNetworkAccessManager(this); // lazy, first search
    }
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
            // Offline-first: fall back to cached/favorite items.
            loadLibraryOffline();
            m_libraryError = m_libraryItems.isEmpty()
                ? QStringLiteral("Could not reach archive.org. Check your connection and try again.")
                : QStringLiteral("Could not reach archive.org. Showing your saved library.");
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
                {QStringLiteral("identifier"), id},
                {QStringLiteral("title"), o.value(QStringLiteral("title")).toString()},
                {QStringLiteral("description"), desc},
                {QStringLiteral("mediaType"), o.value(QStringLiteral("mediatype")).toString()},
                {QStringLiteral("thumbnail"), QStringLiteral("https://archive.org/services/img/%1").arg(id)},
                {QStringLiteral("url"), QStringLiteral("https://archive.org/details/%1").arg(id)},
                {QStringLiteral("isFavorite"),
                 m_vaultUnlocked && m_contentRepo.isFavorite(id)},
            });
        }
        if (m_vaultUnlocked && m_vaultService.isUnlocked() && !m_libraryItems.isEmpty()) {
            // Persist to the desktop cache (30-day TTL, favorites
            // preserved via the isFavorite flag computed above) in
            // one document update; refresh parity lists.
            QVector<moodboost::CachedContentItem> batch;
            batch.reserve(m_libraryItems.size());
            for (const QVariant &v : m_libraryItems) {
                batch.append(cachedFromMap(v.toMap()));
            }
            m_contentRepo.upsertCachedBatch(batch);
            m_libraryFavorites = fetchLibraryCacheList(true);
            m_libraryCache = fetchLibraryCacheList(false);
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
    if (url.isEmpty()) {
        return;
    }
    // Record archive.org item views in content_history (desktop
    // LibraryBridge::openResultItem -> recordView). Other URLs
    // (tel:, helplines) are not library history.
    const QString marker = QStringLiteral("archive.org/details/");
    const qsizetype at = url.indexOf(marker);
    if (at >= 0 && ensureUnlocked()) {
        QString identifier = url.mid(at + marker.size());
        identifier = identifier.section(QLatin1Char('/'), 0, 0)
                         .section(QLatin1Char('?'), 0, 0)
                         .section(QLatin1Char('#'), 0, 0);
        if (!identifier.isEmpty()) {
            recordLibraryView(identifier);
        }
    }
    QDesktopServices::openUrl(QUrl(url));
}

// ---- Vault (desktop JWE parity) --------------------------------------------

void AppController::setVaultStatus(const QString &text) {
    m_vaultStatusText = text;
    emit dataChanged();
}

QVariantMap AppController::passphraseStrength(const QString &passphrase) {
    QString feedback;
    const int score = moodboost::CryptoUtils::evaluatePassphraseStrength(passphrase, &feedback);
    return QVariantMap{
        {QStringLiteral("score"), score},
        {QStringLiteral("feedback"), feedback},
    };
}

int AppController::vaultBackoffRemaining() {
    return m_vaultService.remainingBackoffSeconds();
}

// Called after VaultService create/unlock/import has opened the
// in-memory store (desktop MainBridge::onVaultUnlocked equivalent).
void AppController::onVaultOpen(bool freshCreate) {
    if (!m_vaultService.isUnlocked()) {
        m_vaultService.lockVault();
        setVaultStatus(QStringLiteral("Could not open the vault."));
        return;
    }
    m_vaultUnlocked = true;
    m_storeOk = true;
    m_chatMessages.clear(); // new vault session, no carried-over chat
    m_bestScoreCache.clear();
    if (m_torChat) {
        auto *self = this;
        m_torChat->setSettingsAccessors(
            [self](const QString &k, const QString &f) {
                return self->m_settingsRepo.getString(k, f);
            },
            [self](const QString &k, const QString &v) {
                self->m_settingsRepo.setString(k, v);
                return self->m_vaultService.isUnlocked();
            });
    }
    if (freshCreate) {
        // Persist the theme/language/text-scale chosen before setup
        // into the new vault's protected header.
        moodboost::VaultUiPrefs prefs;
        prefs.theme = m_themeMode;
        prefs.language = m_languageCode;
        prefs.textScale = m_textScale;
        (void)m_vaultService.updateUiPrefs(prefs, nullptr);
    }
    applyUiPrefs();
    m_displayName = m_settingsRepo.displayName();
    m_parityStale = true;
    m_vaultService.recordRecentVault(m_vaultService.vaultFilePath());
    reload(); // refreshes parity state (settings/library/feedback/...)
    m_reminderTimer.start();
    armIdleLock();
    checkReminderNow();
    m_dailyAffirmation = deterministicAffirmation();
    emit dataChanged();
}

bool AppController::createVault(const QString &displayName, const QString &passphrase) {
    if (m_vaultBusy || m_vaultUnlocked) {
        return false;
    }
    if (m_vaultService.vaultExists()) {
        setVaultStatus(QStringLiteral("A vault already exists on this device. Unlock it, or delete the existing vault before creating a new one."));
        return false;
    }
    if (passphrase.size() < 10) {
        setVaultStatus(QStringLiteral("Master passphrase must be at least 10 characters long."));
        return false;
    }
    m_vaultBusy = true;
    setVaultStatus(QStringLiteral("Creating your encrypted vault. This can take a few seconds…"));
    const QString cleanName = displayName.trimmed();
    std::thread([this, passphrase, cleanName]() mutable {
        moodboost::SecureByteBuffer pass = securePassphrase(passphrase);
        const moodboost::VaultResult result = m_vaultService.createVault(pass, cleanName);
        moodboost::scrubMemory(pass.data(), pass.size());
        pass.clear();
        QMetaObject::invokeMethod(this, [this, result]() {
            m_vaultBusy = false;
            if (!result.ok()) {
                setVaultStatus(result.errorMessage.isEmpty()
                                   ? QStringLiteral("Could not create the vault.")
                                   : result.errorMessage);
                return;
            }
            onVaultOpen(true);
            if (!m_vaultUnlocked) {
                return;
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
    if (!m_vaultService.vaultExists()) {
        setVaultStatus(QStringLiteral("No vault found yet. Create one first."));
        return false;
    }
    const int rem = m_vaultService.remainingBackoffSeconds();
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
    std::thread([this, passphrase]() mutable {
        moodboost::SecureByteBuffer pass = securePassphrase(passphrase);
        const moodboost::VaultResult result = m_vaultService.unlockVault(pass);
        moodboost::scrubMemory(pass.data(), pass.size());
        pass.clear();
        QMetaObject::invokeMethod(this, [this, result]() {
            m_vaultBusy = false;
            if (!result.ok()) {
                setVaultStatus(result.errorMessage.isEmpty()
                                   ? QStringLiteral("Incorrect passphrase")
                                   : result.errorMessage);
                const int rem2 = m_vaultService.remainingBackoffSeconds();
                if (rem2 > 0) {
                    m_vaultBackoffSeconds = rem2;
                    m_backoffTimer.start();
                    emit dataChanged();
                }
                return;
            }
            onVaultOpen();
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
    if (m_torChat) {
        m_torChat->clearForLock(); // disconnect + drop RAM lists/engine
        m_torChat->setSettingsAccessors({}, {}); // vault closing
    }
    if (m_ai) {
        m_ai->unloadModel(); // free the model (GBs of RAM) on lock, like desktop
    }
    m_darkOverrideSet = false; // "system" theme honored fresh next unlock
    m_safety.resetTurnWindow();
    m_pendingReflectionId = 0;
    m_pendingMoodReflectionId = 0;
    m_moodReflectionPreview.clear();
    m_moodReflectionCrisis = false;
    m_moodReflectionBusy = false;
    m_pendingImportPassphrase.clear();
    m_vaultService.lockVault(); // flushes pending save, scrubs secrets
    m_vaultUnlocked = false;
    m_storeOk = false;
    m_displayName.clear();
    m_vaultStatusText.clear();
    reload(); // guarded: clears all lists (incl. session chat) while locked
}

void AppController::setDisplayName(const QString &name) {
    if (!ensureUnlocked()) {
        return;
    }
    const QString clean = name.trimmed();
    m_settingsRepo.setDisplayName(clean);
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
    setVaultStatus(QStringLiteral("Re-encrypting vault with the new passphrase…"));
    std::thread([this, currentPassphrase, newPassphrase]() mutable {
        moodboost::SecureByteBuffer current = securePassphrase(currentPassphrase);
        moodboost::SecureByteBuffer next = securePassphrase(newPassphrase);
        const moodboost::VaultResult result = m_vaultService.changePassphrase(current, next);
        moodboost::scrubMemory(current.data(), current.size());
        moodboost::scrubMemory(next.data(), next.size());
        current.clear();
        next.clear();
        QMetaObject::invokeMethod(this, [this, result]() {
            m_vaultBusy = false;
            setVaultStatus(result.ok()
                               ? QStringLiteral("Passphrase changed. Use your new passphrase next time you unlock.")
                               : result.errorMessage);
        }, Qt::QueuedConnection);
    }).detach();
    return true;
}

bool AppController::exportVaultBackup(const QString &backupPassphrase) {
    // Desktop semantics: export is an exact encrypted copy of the
    // live .jwe vault and opens with the current vault passphrase
    // (there is no separate backup passphrase). The QML field is
    // therefore verified against the active passphrase before export.
    if (!ensureUnlocked()) {
        setVaultStatus(QStringLiteral("Unlock your vault first to export an encrypted backup."));
        return false;
    }
    if (m_vaultBusy) {
        return false;
    }
    {
        moodboost::SecureByteBuffer pass = securePassphrase(backupPassphrase);
        const bool matches = m_vaultService.verifyCurrentPassphrase(pass);
        moodboost::scrubMemory(pass.data(), pass.size());
        pass.clear();
        if (!matches) {
            setVaultStatus(QStringLiteral("Enter your current vault passphrase to export. The backup opens with that same passphrase."));
            return false;
        }
    }
    const QString dest = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
                         + QStringLiteral("/moodboost-backup.jwe");
    QDir().mkpath(QFileInfo(dest).absolutePath());
    m_vaultBusy = true;
    setVaultStatus(QStringLiteral("Exporting encrypted backup…"));
    std::thread([this, dest]() {
        const moodboost::VaultResult result = m_vaultService.exportBackup(dest);
        QMetaObject::invokeMethod(this, [this, dest, result]() {
            m_vaultBusy = false;
            if (result.ok()) {
                // Also publish to the shared Download folder so the
                // file is visible to file managers and USB transfer.
                publishToPublicDownloads(QStringLiteral("moodboost-backup.jwe"), dest);
                setVaultStatus(QStringLiteral("Encrypted backup saved to Downloads/moodboost-backup.jwe. Keep it safe, it opens with your vault passphrase."));
            } else {
                setVaultStatus(result.errorMessage.isEmpty()
                                   ? QStringLiteral("Export failed.")
                                   : result.errorMessage);
            }
        }, Qt::QueuedConnection);
    }).detach();
    return true;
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
                  + QStringLiteral("/moodboost-backup.jwe");
    // Prefer a copy already in the shared Download folder (e.g. copied
    // from a PC over USB); fall back to the app-folder copy.
    const QString staged = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
                           + QStringLiteral("/moodboost-backup-import.jwe");
    QDir().mkpath(QFileInfo(staged).absolutePath());
    if (copyFromPublicDownloads(QStringLiteral("moodboost-backup.jwe"), staged)) {
        src = staged;
    }
    if (!QFileInfo::exists(src)) {
        // No fixed-path copy visible to the app (scoped storage hides
        // files owned by other apps): fall back to the system file
        // picker, like desktop, so any .jwe backup can be chosen.
        if (launchBackupPicker(backupPassphrase)) {
            setVaultStatus(QStringLiteral("Choose your .jwe backup file…"));
            return true;
        }
        setVaultStatus(QStringLiteral("No moodboost-backup.jwe found in Downloads. Copy a backup there first."));
        return false;
    }
    startVaultImport(src, backupPassphrase);
    return true;
}

void AppController::startVaultImport(const QString &src, const QString &backupPassphrase) {
    // Desktop semantics: the backup is verified and decrypted first;
    // on success it replaces the vault and the backup passphrase
    // becomes the active vault passphrase. While unlocked this is
    // importBackup(); while locked, importBackupToVaultFile()
    // restores to the default vault path and unlocks.
    m_vaultBusy = true;
    setVaultStatus(QStringLiteral("Verifying encrypted backup…"));
    const bool wasUnlocked = m_vaultUnlocked;
    const QString destVault = m_vaultService.vaultFilePath();
    std::thread([this, src, backupPassphrase, wasUnlocked, destVault]() mutable {
        moodboost::SecureByteBuffer pass = securePassphrase(backupPassphrase);
        const moodboost::VaultResult result = wasUnlocked
            ? m_vaultService.importBackup(src, pass)
            : m_vaultService.importBackupToVaultFile(src, pass, destVault);
        moodboost::scrubMemory(pass.data(), pass.size());
        pass.clear();
        QMetaObject::invokeMethod(this, [this, result, wasUnlocked]() {
            m_vaultBusy = false;
            if (!result.ok()) {
                setVaultStatus(result.errorMessage.isEmpty()
                                   ? QStringLiteral("Import failed.")
                                   : result.errorMessage);
                return;
            }
            onVaultOpen();
            if (m_vaultUnlocked) {
                setVaultStatus(wasUnlocked
                                   ? QStringLiteral("Encrypted backup imported. It now opens with the backup passphrase.")
                                   : QStringLiteral("Vault restored and unlocked."));
            }
        }, Qt::QueuedConnection);
    }).detach();
}

bool AppController::launchBackupPicker(const QString &passphrase) {
#ifndef Q_OS_ANDROID
    Q_UNUSED(passphrase);
    return false; // no SAF picker on host; fixed-path import only
#else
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
#endif
}

#ifdef Q_OS_ANDROID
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
                           + QStringLiteral("/moodboost-backup-picked.jwe");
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
#endif // Q_OS_ANDROID

bool AppController::openExistingFromDownloads() {
    if (m_vaultUnlocked) {
        setVaultStatus(QStringLiteral("A vault is already open."));
        return false;
    }
    if (m_vaultService.vaultExists()) {
        setVaultStatus(QStringLiteral("A vault already exists on this device. Enter your passphrase to unlock it, or import a backup to replace it."));
        return false;
    }
    // Single-file vault: look for moodboost.jwe (or an exported
    // moodboost-backup.jwe) in the shared Download folder first,
    // then the app-specific Download folder.
    const QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    QDir().mkpath(downloads);
    QString src;
    for (const QString &name :
         {QStringLiteral("moodboost.jwe"), QStringLiteral("moodboost-backup.jwe")}) {
        const QString staged = downloads + QStringLiteral("/moodboost-open-") + name;
        if (copyFromPublicDownloads(name, staged)) {
            src = staged;
            break;
        }
        const QString local = downloads + QLatin1Char('/') + name;
        if (QFileInfo::exists(local)) {
            src = local;
            break;
        }
    }
    if (src.isEmpty()) {
        setVaultStatus(QStringLiteral("No moodboost.jwe vault found in Downloads. Copy your .jwe vault file there first."));
        return false;
    }
    QDir().mkpath(m_vaultService.dataDirectory());
    const QString dest = m_vaultService.vaultFilePath();
    QFile::remove(dest);
    if (!QFile::copy(src, dest)) {
        setVaultStatus(QStringLiteral("Could not copy the vault file into the app. Please try again."));
        return false;
    }
    m_vaultService.resetToDefaultVault();
    applyUiPrefs();
    m_vaultService.recordRecentVault(dest);
    setVaultStatus(QStringLiteral("Vault copied. Enter your passphrase to unlock."));
    emit dataChanged();
    return true;
}

void AppController::setDarkMode(bool dark) {
    // Existing QML switch. Under themeMode "system" this is a
    // session-only override: the stored "system" preference (shared
    // with desktop) is NOT overwritten by toggling. Under an explicit
    // light/dark mode it updates that mode, as before. Use
    // setThemeMode() to change the stored mode itself.
    m_darkMode = dark;
    if (m_themeMode == QLatin1String("system")) {
        m_darkOverrideSet = true;
        m_darkOverride = dark;
    } else {
        m_themeMode = dark ? QStringLiteral("dark") : QStringLiteral("light");
        moodboost::VaultUiPrefs prefs;
        prefs.theme = m_themeMode;
        prefs.language = m_languageCode;
        prefs.textScale = m_textScale;
        // Persists only while unlocked (desktop updateUiPrefs rule);
        // the in-memory value still applies for this session.
        (void)m_vaultService.updateUiPrefs(prefs, nullptr);
    }
    emit dataChanged();
}

void AppController::wipeAll() {
    // No reminder may outlive the wiped vault/settings.
    cancelReminderAlarmAndNotification();
    if (m_torChat) {
        m_torChat->clearForLock();
        m_torChat->setSettingsAccessors({}, {});
    }
    if (m_ai) {
        m_ai->cancelGeneration();
    }
    m_safety.resetTurnWindow();
    m_pendingReflectionId = 0;
    m_pendingMoodReflectionId = 0;
    m_lastMoodEntryId = 0;
    m_moodReflectionPreview.clear();
    m_moodReflectionCrisis = false;
    m_moodReflectionBusy = false;
    m_pendingImportPassphrase.clear();
    if (m_vaultUnlocked) {
        m_vaultService.lockVault();
        m_vaultUnlocked = false;
    }
    m_storeOk = false;
    // Best-effort random overwrite + removal of the vault file, any
    // leftover temp/backup sidecars, and the recent-vaults list
    // (desktop secure-wipe file handling).
    const QString vaultPath = m_vaultService.vaultFilePath();
    overwriteAndRemove(vaultPath);
    overwriteAndRemove(vaultPath + QStringLiteral(".tmp"));
    overwriteAndRemove(vaultPath + QStringLiteral(".bak"));
    overwriteAndRemove(QDir(m_vaultService.dataDirectory())
                           .filePath(QStringLiteral("recent_vaults.json")));
    m_vaultService.resetToDefaultVault();
    m_displayName.clear();
    m_darkMode = false;
    m_themeMode = QStringLiteral("system");
    m_darkOverrideSet = false;
    m_crisisAlert = false;
    m_libraryItems.clear();
    m_libraryFavorites.clear();
    m_libraryHistory.clear();
    m_libraryCache.clear();
    m_feedbackEntries.clear();
    m_chatMessages.clear();
    m_reminderDue = false;
    m_reminderMessage.clear();
    m_bestScoreCache.clear();
    m_parityStale = true;
    m_dailyAffirmation = deterministicAffirmation();
    setVaultStatus(QString());
    reload();
}

// ---- Desktop parity: library / feedback / reminders / settings -----------

bool AppController::aiExplicitlyDisabled() const {
    if (!m_vaultUnlocked || !m_vaultService.isUnlocked()) {
        return false;
    }
#ifdef Q_OS_ANDROID
    // Android's frozen QML has no ai_enabled toggle (desktop exposes one
    // on ProfilePage), so an absent desktop key must not leave the
    // Companion page silently dead. Default to enabled; an explicit
    // false in a vault synced from desktop is still honored.
    return !m_settingsRepo.getBool(QStringLiteral("ai_enabled"), true);
#else
    // Desktop parity: absent ai_enabled means disabled
    // (SettingsRepository::aiEnabled default false).
    return !m_settingsRepo.aiEnabled();
#endif
}

bool AppController::appendChat(const QString &role, const QString &content, qint64 atMs) {
    // Session-only, desktop CompanionBridge parity: never persisted.
    appendChatInMemory(role, content, atMs);
    return true;
}

void AppController::appendChatInMemory(const QString &role, const QString &content, qint64 atMs) {
    m_chatMessages.append(QVariantMap{
        {QStringLiteral("id"), qint64(0)},
        {QStringLiteral("role"), role},
        {QStringLiteral("content"), content},
        {QStringLiteral("createdAt"), atMs},
    });
}

bool AppController::systemDark() const {
    QGuiApplication *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance());
    return app && app->styleHints()
           && app->styleHints()->colorScheme() == Qt::ColorScheme::Dark;
}

void AppController::applyLanguage(const QString &code) {
    // Desktop MainBridge::applyLanguage, same candidate paths. Note:
    // current Android QML uses hardcoded strings (no qsTr), so the
    // translator affects C++ tr() strings today; QML localization is
    // a UI-surface gap documented in NOTES.md. No .qm files ship in
    // the Android tree yet (desktop translations/ has bn/es .ts).
    QCoreApplication *coreApp = QCoreApplication::instance();
    if (!coreApp) {
        return;
    }
    if (m_translatorInstalled) {
        coreApp->removeTranslator(&m_translator);
        m_translatorInstalled = false;
    }
    if (code.isEmpty() || code == QLatin1String("en")) {
        return;
    }
    const QString qmName = QStringLiteral("moodboost_%1.qm").arg(code);
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QStringLiteral(":/i18n/%1").arg(qmName),
        QDir(appDir).filePath(QStringLiteral("translations/%1").arg(qmName)),
        QDir(appDir).filePath(qmName),
    };
    for (const QString &path : candidates) {
        if (m_translator.load(path)) {
            coreApp->installTranslator(&m_translator);
            m_translatorInstalled = true;
            break;
        }
    }
}

void AppController::applyTextScale() {
    // Scales the application font (Material controls without an
    // explicit size inherit it). QML texts with hardcoded
    // font.pixelSize do not follow until they bind app.fontScale /
    // app.textScale; see NOTES.md UI-surface gaps.
    QGuiApplication *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance());
    if (!app || m_baseFontPointSize <= 0) {
        return;
    }
    QFont font = app->font();
    font.setPointSizeF(m_baseFontPointSize * m_textScale / 100.0);
    app->setFont(font);
}

void AppController::applyUiPrefs() {
    const moodboost::VaultUiPrefs prefs = m_vaultService.readUiPrefs();
    const QString mode = prefs.theme.trimmed().toLower();
    m_themeMode = (mode == QLatin1String("light") || mode == QLatin1String("dark")
                   || mode == QLatin1String("system"))
                      ? mode
                      : QStringLiteral("system");
    m_darkMode = m_darkOverrideSet ? m_darkOverride
                 : m_themeMode == QLatin1String("dark") ? true
                 : m_themeMode == QLatin1String("light") ? false
                                                          : systemDark();
    const QString language = prefs.language.trimmed().toLower();
    const QString nextLanguage = language.isEmpty() ? QStringLiteral("en") : language;
    if (nextLanguage != m_languageCode) {
        m_languageCode = nextLanguage;
        applyLanguage(m_languageCode);
    }
    m_textScale = std::clamp(prefs.textScale, 85, 150);
    applyTextScale();
}

void AppController::refreshParityState() {
    if (!m_vaultUnlocked || !m_vaultService.isUnlocked()) {
        return;
    }
    // Shared desktop keys, desktop defaults (SettingsRepository).
    // Unknown/platform keys are never touched here, so desktop-only
    // keys round-trip unclobbered.
    m_reduceMotion = m_settingsRepo.getBool(QStringLiteral("reduce_motion"), false);
    m_autoLockMinutes = m_settingsRepo.autoLockMinutes();
    m_helplineCountry = m_settingsRepo.helplineCountry();
#ifdef Q_OS_ANDROID
    // No toggle in the frozen QML: absent key defaults to enabled (see
    // aiExplicitlyDisabled); explicit false still disables.
    m_aiEnabled = m_settingsRepo.getBool(QStringLiteral("ai_enabled"), true);
#else
    m_aiEnabled = m_settingsRepo.aiEnabled(); // desktop default false
#endif
    m_onlineContentEnabled = m_settingsRepo.onlineContentEnabled();
    m_torChatEnabled = m_settingsRepo.torChatEnabled();
    m_firstRunCompleted = m_settingsRepo.firstRunCompleted();
    m_notificationsEnabled = m_settingsRepo.notificationsEnabled();
    m_reminderEnabled = m_settingsRepo.dailyReminderEnabled();
    m_reminderTime = m_settingsRepo.reminderTime();
    m_notificationPermissionRequested =
        m_notificationPermissionRequested
        || m_settingsRepo.getBool(QStringLiteral("notification_permission_requested"), false);

    m_contentRepo.purgeExpired(QDateTime::currentMSecsSinceEpoch());
    m_libraryFavorites = fetchLibraryCacheList(true);
    m_libraryCache = fetchLibraryCacheList(false);
    m_libraryHistory = fetchLibraryHistoryList();
    m_feedbackEntries.clear();
    for (const moodboost::FeedbackEntry &entry : m_feedbackRepo.fetchAll()) {
        m_feedbackEntries.append(feedbackToMap(entry));
    }

    // Unlock/refresh is a re-arm point: it closes the gap after a
    // reboot, force-stop, or app update cleared the alarm (no
    // plaintext schedule mirror exists for a boot receiver).
    refreshNotificationPermissionState();
    syncReminderAlarm();
}

// Library -----------------------------------------------------------------

QVariantList AppController::fetchLibraryCacheList(bool favoritesOnly) const {
    QVariantList out;
    for (const moodboost::CachedContentItem &item : m_contentRepo.fetchAllCached(favoritesOnly)) {
        out.append(cachedToMap(item));
    }
    return out;
}

QVariantList AppController::fetchLibraryHistoryList() const {
    // Most recent view per item, joined with cached metadata when the
    // cache row still exists (desktop history stores refs only in the
    // contentHistory collection; ContentRepository has no history
    // fetch, so read the collection through VaultStore).
    QMap<QString, qint64> latestByRef;
    for (const QJsonValue &value : m_vaultService.store().array(QStringLiteral("contentHistory"))) {
        const QJsonObject obj = value.toObject();
        if (obj.value(QStringLiteral("source")).toString() != QLatin1String("ia")) {
            continue;
        }
        const QString ref = obj.value(QStringLiteral("contentRef")).toString();
        const qint64 viewedAt = obj.value(QStringLiteral("viewedAt")).toInteger(0);
        if (!ref.isEmpty() && viewedAt > latestByRef.value(ref, 0)) {
            latestByRef.insert(ref, viewedAt);
        }
    }
    QVector<QPair<qint64, QString>> sorted;
    sorted.reserve(latestByRef.size());
    for (auto it = latestByRef.constBegin(); it != latestByRef.constEnd(); ++it) {
        sorted.append({it.value(), it.key()});
    }
    std::sort(sorted.begin(), sorted.end(),
              [](const QPair<qint64, QString> &a, const QPair<qint64, QString> &b) {
                  return a.first > b.first;
              });
    QVariantList out;
    for (const auto &pair : sorted) {
        if (out.size() >= 100) {
            break;
        }
        const QString &identifier = pair.second;
        const std::optional<moodboost::CachedContentItem> cached =
            m_contentRepo.findCached(identifier);
        QString url = cached.has_value() ? cached->mediaUrl : QString();
        if (url.isEmpty()) {
            url = QStringLiteral("https://archive.org/details/%1").arg(identifier);
        }
        out.append(QVariantMap{
            {QStringLiteral("id"), identifier},
            {QStringLiteral("identifier"), identifier},
            {QStringLiteral("viewedAt"), pair.first},
            {QStringLiteral("title"), cached.has_value() ? cached->title : QString()},
            {QStringLiteral("description"),
             cached.has_value() ? cached->description : QString()},
            {QStringLiteral("mediaType"),
             cached.has_value() ? cached->mediaType : QString()},
            {QStringLiteral("url"), url},
            {QStringLiteral("mediaUrl"),
             cached.has_value() ? cached->mediaUrl : QString()},
            {QStringLiteral("isFavorite"),
             cached.has_value() && cached->isFavorite},
            {QStringLiteral("thumbnail"),
             QStringLiteral("https://archive.org/services/img/%1").arg(identifier)},
        });
    }
    return out;
}

bool AppController::setLibraryFavorite(const QString &identifier, bool favorite) {
    if (!ensureUnlocked() || identifier.trimmed().isEmpty()) {
        return false;
    }
    const QString id = identifier.trimmed();
    bool ok = false;
    if (favorite) {
        // Preserve known metadata: an item favorited from History (or
        // Favorites/cache) may no longer be in the current result list,
        // and its cache row may already have expired and been purged.
        // Upserting the known item as a favorite recreates/retains the
        // row with no expiry; the stub upsert below is the fallback
        // guarantee when no metadata is known anywhere.
        for (const QVariantList *list :
             {&m_libraryItems, &m_libraryHistory, &m_libraryFavorites,
              &m_libraryCache}) {
            for (const QVariant &v : *list) {
                QVariantMap item = v.toMap();
                if (item.value(QStringLiteral("identifier"),
                               item.value(QStringLiteral("id"))).toString() != id) {
                    continue;
                }
                item.insert(QStringLiteral("identifier"), id);
                if (item.value(QStringLiteral("title")).toString().trimmed().isEmpty()) {
                    item.insert(QStringLiteral("title"), id);
                }
                item.insert(QStringLiteral("isFavorite"), true);
                ok = m_contentRepo.upsertCachedContent(cachedFromMap(item));
                break;
            }
            if (ok) {
                break;
            }
        }
    }
    if (!ok) {
        ok = m_contentRepo.setFavorite(id, favorite);
        if (!ok && favorite) {
            // Cache row already expired/was purged (e.g. favoriting
            // from History): retain a favorite stub so the star
            // sticks and can never expire, until a search refresh
            // upserts real metadata over it.
            moodboost::CachedContentItem stub;
            stub.identifier = id;
            stub.title = id;
            stub.mediaType = QStringLiteral("audio");
            stub.isFavorite = true;
            ok = m_contentRepo.upsertCachedContent(stub);
        }
    }
    if (ok) {
        m_libraryFavorites = fetchLibraryCacheList(true);
        m_libraryCache = fetchLibraryCacheList(false);
        m_libraryHistory = fetchLibraryHistoryList();
        for (QVariant &v : m_libraryItems) {
            QVariantMap item = v.toMap();
            if (item.value(QStringLiteral("identifier"),
                           item.value(QStringLiteral("id"))).toString() == id) {
                item.insert(QStringLiteral("isFavorite"), favorite);
                v = item;
            }
        }
        emit dataChanged();
    }
    return ok;
}

bool AppController::toggleLibraryFavorite(const QString &identifier) {
    return setLibraryFavorite(identifier, !isLibraryFavorite(identifier));
}

bool AppController::isLibraryFavorite(const QString &identifier) {
    return ensureUnlocked() && m_contentRepo.isFavorite(identifier.trimmed());
}

bool AppController::recordLibraryView(const QString &identifier) {
    if (!ensureUnlocked() || identifier.trimmed().isEmpty()) {
        return false;
    }
    const QString id = identifier.trimmed();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    // One open, one record: the library UI records the view and then
    // opens the archive.org URL, whose handler records it again.
    // Coalesce a repeat record of the same item within a few seconds;
    // a genuinely later re-open records a new view (desktop
    // ContentRepository::recordView appends unconditionally).
    constexpr qint64 kCoalesceWindowMs = 5000;
    for (const QJsonValue &value : m_vaultService.store().array(QStringLiteral("contentHistory"))) {
        const QJsonObject obj = value.toObject();
        if (obj.value(QStringLiteral("source")).toString() == QLatin1String("ia")
            && obj.value(QStringLiteral("contentRef")).toString() == id
            && qAbs(obj.value(QStringLiteral("viewedAt")).toInteger(0) - now)
                   <= kCoalesceWindowMs) {
            m_libraryHistory = fetchLibraryHistoryList();
            emit dataChanged();
            return true;
        }
    }
    m_contentRepo.recordView(QStringLiteral("ia"), id, now);
    m_libraryHistory = fetchLibraryHistoryList();
    emit dataChanged();
    return true;
}

void AppController::clearLibraryHistory() {
    if (!ensureUnlocked()) {
        return;
    }
    // ContentRepository has no history clear; empty the collection
    // through VaultStore (one change notification, one save).
    m_vaultService.store().setArray(QStringLiteral("contentHistory"), QJsonArray());
    m_libraryHistory.clear();
    emit dataChanged();
}

void AppController::loadLibraryOffline() {
    if (!ensureUnlocked()) {
        return;
    }
    m_contentRepo.purgeExpired(QDateTime::currentMSecsSinceEpoch());
    m_libraryFavorites = fetchLibraryCacheList(true);
    m_libraryCache = fetchLibraryCacheList(false);
    m_libraryHistory = fetchLibraryHistoryList();
    m_libraryItems = m_libraryCache; // favorites first (repository order)
}

void AppController::refreshLibraryCache() {
    if (!ensureUnlocked()) {
        return;
    }
    loadLibraryOffline(); // libraryItems becomes the offline cache
    emit dataChanged();
}

// Feedback ----------------------------------------------------------------

bool AppController::submitFeedback(const QString &type, int rating, const QString &message) {
    // Desktop FeedbackBridge::saveFeedback: empty message rejected,
    // rating clamped 1..5 by the repository, stored verbatim.
    if (!ensureUnlocked() || message.trimmed().isEmpty()) {
        return false;
    }
    moodboost::FeedbackEntry entry;
    entry.type = type.trimmed().isEmpty() ? QStringLiteral("General") : type.trimmed();
    entry.rating = rating;
    entry.message = message.trimmed();
    entry.createdAt = QDateTime::currentMSecsSinceEpoch();
    if (m_feedbackRepo.insert(entry) <= 0) {
        return false;
    }
    m_feedbackEntries.clear();
    for (const moodboost::FeedbackEntry &stored : m_feedbackRepo.fetchAll()) {
        m_feedbackEntries.append(feedbackToMap(stored));
    }
    emit dataChanged();
    return true;
}

bool AppController::deleteFeedback(qint64 id) {
    if (!ensureUnlocked() || !m_feedbackRepo.remove(id)) {
        return false;
    }
    m_feedbackEntries.clear();
    for (const moodboost::FeedbackEntry &stored : m_feedbackRepo.fetchAll()) {
        m_feedbackEntries.append(feedbackToMap(stored));
    }
    emit dataChanged();
    return true;
}

QString AppController::feedbackPlainText() {
    if (!ensureUnlocked()) {
        return {};
    }
    return m_feedbackRepo.formatAsPlainText();
}

bool AppController::exportFeedbackPlainText() {
#ifndef Q_OS_ANDROID
    // Host build: no MediaStore Downloads to publish to, and the
    // desktop app owns its own feedback export. Report failure
    // rather than silently writing plaintext somewhere unexpected.
    return false;
#else
    if (!ensureUnlocked()) {
        return false;
    }
    // Plaintext by design, mirroring the desktop feedback export:
    // the QML caller warning-gates this, there is no passphrase.
    // Content is never logged.
    const QByteArray text = feedbackPlainText().toUtf8();
    const QString staging = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
                            + QStringLiteral("/moodboost-feedback.txt");
    QDir().mkpath(QFileInfo(staging).absolutePath());
    {
        QFile out(staging);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return false;
        }
        out.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        if (out.write(text) != text.size()) {
            out.close();
            QFile::remove(staging);
            return false;
        }
        out.close();
    }
    const bool ok = publishToPublicDownloads(QStringLiteral("moodboost-feedback.txt"),
                                             staging, QStringLiteral("text/plain"));
    // The staging copy is plaintext in the app folder: never leave
    // it behind, whether publishing worked or not.
    QFile::remove(staging);
    return ok;
#endif
}

// Reminders ---------------------------------------------------------------

void AppController::setReminderEnabled(bool enabled) {
    if (!ensureUnlocked()) {
        return;
    }
    m_reminderEnabled = enabled;
    m_settingsRepo.setDailyReminderEnabled(enabled);
    refreshNotificationPermissionState();
    syncReminderAlarm();
    emit dataChanged();
}

void AppController::setReminderTime(const QString &hhmm) {
    if (!ensureUnlocked()) {
        return;
    }
    QTime parsed = QTime::fromString(hhmm.trimmed(), QStringLiteral("HH:mm"));
    if (!parsed.isValid()) {
        parsed = QTime::fromString(hhmm.trimmed(), QStringLiteral("H:mm"));
    }
    if (!parsed.isValid()) {
        return;
    }
    m_reminderTime = parsed.toString(QStringLiteral("HH:mm"));
    m_settingsRepo.setReminderTime(m_reminderTime);
    syncReminderAlarm(); // replaces the armed alarm (same PendingIntent)
    emit dataChanged();
}

void AppController::setNotificationsEnabled(bool enabled) {
    if (!ensureUnlocked()) {
        return;
    }
    m_notificationsEnabled = enabled;
    m_settingsRepo.setNotificationsEnabled(enabled);
    refreshNotificationPermissionState();
    syncReminderAlarm();
    emit dataChanged();
}

void AppController::checkReminderNow() {
    checkReminder(QDate::currentDate(), QTime::currentTime());
}

void AppController::checkReminder(const QDate &today, const QTime &now) {
    // Desktop ReminderService::checkNow, adapted: fires at most once
    // per day, exact minute or within a 1-hour late grace window,
    // generic text only. This in-app poller runs while the process
    // is alive and the vault is unlocked; background/killed delivery
    // is the Java receiver's inexact alarm (syncReminderAlarm()).
    if (!m_vaultUnlocked || !m_reminderEnabled || !m_notificationsEnabled) {
        return;
    }
    if (!today.isValid() || !now.isValid() || m_reminderLastFiredDate == today) {
        return;
    }
    QTime target = QTime::fromString(m_reminderTime.trimmed(), QStringLiteral("HH:mm"));
    if (!target.isValid()) {
        target = QTime::fromString(m_reminderTime.trimmed(), QStringLiteral("H:mm"));
    }
    if (!target.isValid()) {
        return;
    }
    const bool exactMinute = now.hour() == target.hour() && now.minute() == target.minute();
    const bool withinGrace = now >= target && target.secsTo(now) <= 3600;
    if (!exactMinute && !withinGrace) {
        return;
    }
    m_reminderLastFiredDate = today;
    m_reminderDue = true;
    m_reminderMessage = tr("Time for your daily check-in.");
    emit reminderFired(m_reminderMessage);
    // Also post the shade notification when the user is not actively
    // looking at the app (the in-app dialog covers the foreground
    // case). Dedupe with the scheduled alarm: both paths post with
    // the same fixed notification id in ReminderReceiver, so the
    // later post replaces the earlier one and the shade never holds
    // two entries for the same day.
    if (QGuiApplication::applicationState() != Qt::ApplicationActive) {
        postReminderNotification(m_reminderMessage);
    }
    emit dataChanged();
}

void AppController::dismissReminder() {
    m_reminderDue = false;
    m_reminderMessage.clear();
#ifdef Q_OS_ANDROID
    callReminderCancelNotification(); // clear the shade entry too
#endif
    emit dataChanged();
}

void AppController::refreshNotificationPermissionState() {
#ifdef Q_OS_ANDROID
    const QString state = computeNotificationPermissionState(m_notificationPermissionRequested);
#else
    const QString state = QStringLiteral("unsupported");
#endif
    if (state == QLatin1String("granted") && !m_notificationPermissionRequested) {
        // Granted implies a request happened (or a settings grant):
        // remember it so a later revoke reads as "denied", not
        // "notDetermined".
        m_notificationPermissionRequested = true;
        if (ensureUnlocked()) {
            m_settingsRepo.setBool(QStringLiteral("notification_permission_requested"), true);
        }
    }
    if (state == m_notificationPermissionState) {
        return;
    }
    m_notificationPermissionState = state;
    syncReminderAlarm(); // grant arms, revoke/disabled cancels (if unlocked)
    emit dataChanged();
}

void AppController::settleNotificationPermissionRequest() {
    if (!m_notificationPermissionRequestPending) {
        return;
    }
    m_notificationPermissionRequestPending = false;
    m_notificationPermissionPollTimer.stop();
    if (!m_notificationPermissionRequested) {
        m_notificationPermissionRequested = true;
        if (ensureUnlocked()) {
            m_settingsRepo.setBool(QStringLiteral("notification_permission_requested"), true);
        }
    }
}

void AppController::requestNotificationPermission() {
#ifdef Q_OS_ANDROID
    refreshNotificationPermissionState();
    if (m_notificationPermissionState == QLatin1String("granted")) {
        syncReminderAlarm();
        return;
    }
    if (QNativeInterface::QAndroidApplication::sdkVersion() < 33) {
        return; // no runtime permission below Android 13
    }
    if (!QNativeInterface::QAndroidApplication::isActivityContext()) {
        return; // only an Activity can show the permission dialog
    }
    m_notificationPermissionRequestPending = true;
    m_notificationPermissionPollTicks = 0;
    m_notificationPermissionPollTimer.start();
    // Activity.requestPermissions must run on the Android main
    // thread. The result is observed via applicationStateChanged +
    // the poll timer (see constructor), not an activity-result
    // callback, which QtActivity reserves for Qt's own requests.
    (void)QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]() -> QVariant {
        const QJniObject ctx = QNativeInterface::QAndroidApplication::context();
        if (ctx.isValid() && QNativeInterface::QAndroidApplication::isActivityContext()) {
            QJniEnvironment env;
            jobjectArray permissions = makeStringArray(
                env, {QString::fromLatin1(kPostNotificationsPermission)});
            ctx.callMethod<void>("requestPermissions", "([Ljava/lang/String;I)V",
                                 permissions, 4243);
            env->DeleteLocalRef(permissions);
        }
        return QVariant();
    });
#endif
}

void AppController::syncReminderAlarm() {
#ifdef Q_OS_ANDROID
    if (!m_vaultUnlocked) {
        // Settings live in the encrypted vault and are unknown while
        // locked; an already-armed alarm must survive lock,
        // backgrounding, and process kill untouched.
        return;
    }
    if (m_reminderEnabled && m_notificationsEnabled
        && m_notificationPermissionState == QLatin1String("granted")) {
        QTime target = QTime::fromString(m_reminderTime.trimmed(), QStringLiteral("HH:mm"));
        if (!target.isValid()) {
            target = QTime::fromString(m_reminderTime.trimmed(), QStringLiteral("H:mm"));
        }
        if (target.isValid()) {
            // Generic text only, never journal content. Strings are
            // captured now (current language) and carried in the
            // alarm extras; a language change re-arms on next unlock.
            callReminderSchedule(target.hour(), target.minute(),
                                 QStringLiteral("Moodboost"),
                                 tr("Time for your daily check-in."),
                                 tr("Daily reminder"));
            return;
        }
    }
    callReminderCancel();
#endif
}

void AppController::cancelReminderAlarmAndNotification() {
#ifdef Q_OS_ANDROID
    callReminderCancel();
#endif
}

void AppController::postReminderNotification(const QString &message) {
#ifdef Q_OS_ANDROID
    if (!m_notificationsEnabled
        || m_notificationPermissionState != QLatin1String("granted")) {
        return;
    }
    callReminderShowNotification(QStringLiteral("Moodboost"), message,
                                 tr("Daily reminder"));
#else
    Q_UNUSED(message);
#endif
}

// Settings ----------------------------------------------------------------

void AppController::setThemeMode(const QString &mode) {
    const QString normalized = mode.trimmed().toLower();
    if (normalized != QLatin1String("system") && normalized != QLatin1String("light")
        && normalized != QLatin1String("dark")) {
        return;
    }
    m_themeMode = normalized;
    m_darkOverrideSet = false;
    m_darkMode = m_themeMode == QLatin1String("dark") ? true
                 : m_themeMode == QLatin1String("light") ? false
                                                         : systemDark();
    moodboost::VaultUiPrefs prefs;
    prefs.theme = m_themeMode;
    prefs.language = m_languageCode;
    prefs.textScale = m_textScale;
    // Persists in the JWE protected header while unlocked; while
    // locked it applies to this session only (desktop rule: unlock
    // before changing a locked vault's UI preferences).
    (void)m_vaultService.updateUiPrefs(prefs, nullptr);
    emit dataChanged();
}

void AppController::cycleThemeMode() {
    // Desktop MainBridge::cycleTheme order.
    setThemeMode(m_themeMode == QLatin1String("system") ? QStringLiteral("light")
                 : m_themeMode == QLatin1String("light") ? QStringLiteral("dark")
                                                         : QStringLiteral("system"));
}

void AppController::setLanguageCode(const QString &code) {
    const QString normalized = code.trimmed().toLower();
    if (normalized.isEmpty()) {
        return;
    }
    m_languageCode = normalized;
    moodboost::VaultUiPrefs prefs;
    prefs.theme = m_themeMode;
    prefs.language = m_languageCode;
    prefs.textScale = m_textScale;
    (void)m_vaultService.updateUiPrefs(prefs, nullptr);
    applyLanguage(m_languageCode);
    m_dailyAffirmation = deterministicAffirmation();
    emit dataChanged();
}

void AppController::setTextScale(int percent) {
    m_textScale = std::clamp(percent, 85, 150);
    moodboost::VaultUiPrefs prefs;
    prefs.theme = m_themeMode;
    prefs.language = m_languageCode;
    prefs.textScale = m_textScale;
    (void)m_vaultService.updateUiPrefs(prefs, nullptr);
    applyTextScale();
    emit dataChanged();
}

void AppController::setReduceMotion(bool reduce) {
    if (!ensureUnlocked()) {
        return;
    }
    m_reduceMotion = reduce;
    m_settingsRepo.setBool(QStringLiteral("reduce_motion"), reduce);
    emit dataChanged();
}

void AppController::setAutoLockMinutes(int minutes) {
    if (!ensureUnlocked()) {
        return;
    }
    m_autoLockMinutes = std::clamp(minutes, 1, 60);
    m_settingsRepo.setAutoLockMinutes(m_autoLockMinutes);
    armIdleLock();
    emit dataChanged();
}

void AppController::armIdleLock() {
    // Desktop IdleLockService equivalent: lock after autoLockMinutes
    // without user activity while unlocked. (Main.qml additionally
    // locks immediately on backgrounding; that stricter Android
    // behavior is unchanged.)
    if (!m_vaultUnlocked) {
        m_idleLockTimer.stop();
        return;
    }
    if (QCoreApplication *app = QCoreApplication::instance()) {
        app->removeEventFilter(this); // avoid duplicate installs
        app->installEventFilter(this);
    }
    m_idleLockTimer.start(m_autoLockMinutes * 60 * 1000);
}

bool AppController::eventFilter(QObject *watched, QEvent *event) {
    if (m_vaultUnlocked) {
        switch (event->type()) {
        case QEvent::MouseMove:
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::Wheel:
        case QEvent::KeyPress:
        case QEvent::KeyRelease:
        case QEvent::TouchBegin:
        case QEvent::TouchUpdate:
            m_idleLockTimer.start(m_autoLockMinutes * 60 * 1000);
            break;
        default:
            break;
        }
    }
    return QObject::eventFilter(watched, event);
}

void AppController::setHelplineCountry(const QString &countryCode) {
    if (!ensureUnlocked() || countryCode.trimmed().isEmpty()) {
        return;
    }
    // Desktop setHelplineCountryChoice: value + explicit + asked.
    m_helplineCountry = countryCode.trimmed().toUpper();
    m_vaultService.store().beginBatch();
    m_settingsRepo.setHelplineCountryExplicitlyChosen(m_helplineCountry);
    m_vaultService.store().endBatch();
    emit dataChanged();
}

QVariantList AppController::helplinesForCountry(const QString &countryCode) {
    const QString code = countryCode.trimmed().toUpper();
    QVariantList out;
    for (const QVariant &v : m_helplines) {
        if (v.toMap().value(QStringLiteral("code")).toString() == code) {
            out.append(v);
        }
    }
    if (out.isEmpty()) {
        for (const QVariant &v : m_helplines) {
            if (v.toMap().value(QStringLiteral("code")).toString() == QLatin1String("INTL")) {
                out.append(v);
            }
        }
    }
    return out;
}

void AppController::setAiEnabled(bool enabled) {
    if (!ensureUnlocked()) {
        return;
    }
    m_aiEnabled = enabled;
    m_settingsRepo.setAiEnabled(enabled);
    emit dataChanged();
}


void AppController::setOnlineContentEnabled(bool enabled) {
    if (!ensureUnlocked()) {
        return;
    }
    m_onlineContentEnabled = enabled;
    m_settingsRepo.setOnlineContentEnabled(enabled);
    emit dataChanged();
}

void AppController::setTorChatEnabled(bool enabled) {
    if (!ensureUnlocked()) {
        return;
    }
    m_torChatEnabled = enabled;
    m_settingsRepo.setTorChatEnabled(enabled);
    emit dataChanged();
}

void AppController::setFirstRunCompleted(bool completed) {
    if (!ensureUnlocked()) {
        return;
    }
    m_firstRunCompleted = completed;
    m_settingsRepo.setFirstRunCompleted(completed);
    emit dataChanged();
}

QString AppController::draft(const QString &key) {
    // Desktop draft_<key> settings entries.
    return ensureUnlocked() ? m_settingsRepo.getString(QStringLiteral("draft_") + key)
                            : QString();
}

void AppController::setDraft(const QString &key, const QString &text) {
    if (ensureUnlocked() && !key.isEmpty()) {
        m_settingsRepo.setString(QStringLiteral("draft_") + key, text);
    }
}

void AppController::clearDraft(const QString &key) {
    if (ensureUnlocked() && !key.isEmpty()) {
        m_settingsRepo.setString(QStringLiteral("draft_") + key, QString());
    }
}

QString AppController::settingValue(const QString &key, const QString &fallback) {
    return ensureUnlocked() ? m_settingsRepo.getString(key, fallback) : fallback;
}

void AppController::setSettingValue(const QString &key, const QString &value) {
    if (ensureUnlocked() && !key.isEmpty()) {
        m_settingsRepo.setString(key, value);
    }
}

// Tor settings (desktop SettingsRepository keys/defaults/clamps).
QString AppController::torSocksHost() {
    return ensureUnlocked() ? m_settingsRepo.torSocksHost() : QStringLiteral("127.0.0.1");
}
void AppController::setTorSocksHost(const QString &host) {
    if (ensureUnlocked()) {
        m_settingsRepo.setTorSocksHost(host);
    }
}
int AppController::torSocksPort() {
    return ensureUnlocked() ? m_settingsRepo.torSocksPort() : 9050;
}
void AppController::setTorSocksPort(int port) {
    if (ensureUnlocked()) {
        m_settingsRepo.setTorSocksPort(port);
    }
}
QString AppController::torOnionHost() {
    // Desktop default relay when no override is stored (same host
    // TorChat defaults to).
    return ensureUnlocked() ? m_settingsRepo.torOnionHost() : QString();
}
void AppController::setTorOnionHost(const QString &host) {
    if (ensureUnlocked()) {
        m_settingsRepo.setTorOnionHost(host);
    }
}
int AppController::torOnionPort() {
    return ensureUnlocked() ? m_settingsRepo.torOnionPort() : 6667;
}
void AppController::setTorOnionPort(int port) {
    if (ensureUnlocked()) {
        m_settingsRepo.setTorOnionPort(port);
    }
}
bool AppController::torOnionUseTls() {
    return ensureUnlocked() && m_settingsRepo.torOnionUseTls();
}
void AppController::setTorOnionUseTls(bool useTls) {
    if (ensureUnlocked()) {
        m_settingsRepo.setTorOnionUseTls(useTls);
    }
}

// ---- Misc ----------------------------------------------------------------

QString AppController::appVersion() const {
    return QCoreApplication::applicationVersion();
}

QString AppController::debugInfoText() const {
    // Desktop About > Debug Info tab, adapted to Android values.
    const moodboost::VaultUiPrefs prefs = m_vaultService.readUiPrefs();
    QString cryptoVersion;
    const bool backendOk = moodboost::JweVault::verifyBackend(&cryptoVersion);
    return QStringLiteral(
               "Moodboost Android %1\n"
               "Qt: %2 (Platform: %3)\n"
               "OS: %4 (%5)\n"
               "Vault: JWE PBES2-HS512+A256KW + A256GCM (%6)\n"
               "Theme: %7 (Effective: %8)\n"
               "Text Scale: %9%\n"
               "Language: %10\n")
        .arg(QCoreApplication::applicationVersion(),
             QString::fromLatin1(qVersion()),
             QGuiApplication::platformName(),
             QSysInfo::prettyProductName(),
             QSysInfo::currentCpuArchitecture(),
             backendOk && !cryptoVersion.isEmpty() ? cryptoVersion
                                                  : QStringLiteral("Unavailable"),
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
    if (!ensureUnlocked()) {
        return 0;
    }
    const QString id = normalizedGameId(game);
    const QString cacheKey = id + QLatin1Char('|') + variant;
    if (m_bestScoreCache.contains(cacheKey)) {
        return m_bestScoreCache.value(cacheKey);
    }
    const int best = m_gameStatsRepo.getOrDefault(id, variant).highScore;
    m_bestScoreCache.insert(cacheKey, best);
    return best;
}

int AppController::bestScore(const QString &game) {
    return bestScoreFor(game, QString());
}

void AppController::submitScoreFor(const QString &game, int score, const QString &variant) {
    if (!ensureUnlocked()) {
        return;
    }
    const QString id = normalizedGameId(game);
    const int before = bestScoreFor(game, variant);
    if (score > before) {
        // Only an improved best touches the vault (single upsert;
        // the debounced encrypted save coalesces bursts).
        m_gameStatsRepo.recordScore(id, score, variant);
        m_bestScoreCache.insert(id + QLatin1Char('|') + variant, score);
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
    if (!ensureUnlocked()) {
        return 0;
    }
    return m_gameStatsRepo.getOrDefault(normalizedGameId(game), variant)
        .bestTimeMs.value_or(0);
}

void AppController::submitTime(const QString &game, qint64 elapsedMs, const QString &variant) {
    if (!ensureUnlocked() || elapsedMs < 0) {
        return;
    }
    m_gameStatsRepo.recordCompletionTime(normalizedGameId(game), elapsedMs, variant);
    ++m_gameStatsRevision;
    emit dataChanged();
}

QVariantMap AppController::matchRecord(const QString &game, const QString &variant) {
    if (!ensureUnlocked()) {
        return QVariantMap{
            {QStringLiteral("wins"), 0},
            {QStringLiteral("losses"), 0},
            {QStringLiteral("draws"), 0},
            {QStringLiteral("highScore"), 0},
            {QStringLiteral("bestTimeMs"), 0},
            {QStringLiteral("hasBestTime"), false},
        };
    }
    return gameStatToMap(m_gameStatsRepo.getOrDefault(normalizedGameId(game), variant));
}

void AppController::recordOutcome(const QString &game, int outcome, const QString &variant) {
    if (!ensureUnlocked()) {
        return;
    }
    m_gameStatsRepo.recordMatchOutcome(normalizedGameId(game), outcome, variant);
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
    if (!m_vaultUnlocked || !m_vaultService.isUnlocked()) {
        return false;
    }
    return m_achievementRepo.isUnlocked(achievementId);
}

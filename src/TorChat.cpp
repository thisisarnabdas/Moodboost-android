// SPDX-License-Identifier: GPL-3.0-or-later
#include "TorChat.h"

#include "core/ModerationEngine.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkProxy>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <span>
#include <utility>

#ifdef Q_OS_ANDROID
#include <dlfcn.h>
#endif

namespace {

// Same default relay as the desktop app (CMake cache defaults there).
// These are defaults only now: relay/channel/socks are settings (see
// TorChat.h), defaulting to exactly these values so the room is not split.
constexpr const char *kOnionHost = "oftcnet6xg6roj6d7id4y4cu6dchysacqj2ldgea73qzdagufflqxrid.onion";
constexpr quint16 kOnionPort = 6667;
constexpr int kMaxOutgoingChars = 400;
constexpr int kMaxAttempts = 40; // ~2 min of bootstrap retries
constexpr int kRetryDelayMs = 3000;
// Desktop transcript cap (TorChatBridge kMaxTranscriptMessages). RAM:
// 500 QVariantMaps with <=400-char bodies is well under 1 MB worst case,
// fine on cheap Android; messages are RAM-only and cleared on disconnect.
constexpr int kMaxHistoryMessages = 500;
// Desktop ChatModerationLockStore::kLockDurationMs.
constexpr qint64 kLockDurationMs = 7LL * 24 * 60 * 60 * 1000;

// Desktop notice strings, same translation context ("TorChatWidget") so
// desktop .ts files apply unchanged if the coordinator imports them.
QString trText(const char *text) {
    return QCoreApplication::translate("TorChatWidget", text);
}

bool isValidLockCategoryKey(const QString &key) {
    const QString clean = key.trimmed().toLower();
    return clean == QLatin1String("abuse") || clean == QLatin1String("sexual")
        || clean == QLatin1String("threat") || clean == QLatin1String("spam")
        || clean == QLatin1String("harmful");
}

QString lockReasonText(const QString &key) {
    if (key == QLatin1String("abuse")) return trText("abuse or harassment");
    if (key == QLatin1String("sexual")) return trText("sexual content");
    if (key == QLatin1String("threat")) return trText("threats or violence");
    if (key == QLatin1String("spam")) return trText("spam");
    return trText("messages that break the group chat rules");
}

bool containsSender(const QStringList &list, const QString &sender) {
    const QString clean = sender.trimmed();
    if (clean.isEmpty()) return false;
    for (const QString &entry : list) {
        if (entry.compare(clean, Qt::CaseInsensitive) == 0) return true;
    }
    return false;
}

bool addSender(QStringList &list, const QString &sender) {
    const QString clean = sender.trimmed();
    if (clean.isEmpty() || containsSender(list, clean)) return false;
    list.append(clean);
    return true;
}

bool removeSender(QStringList &list, const QString &sender) {
    const QString clean = sender.trimmed();
    if (clean.isEmpty()) return false;
    for (int i = list.size() - 1; i >= 0; --i) {
        if (list.at(i).compare(clean, Qt::CaseInsensitive) == 0) {
            list.removeAt(i);
            return true;
        }
    }
    return false;
}

QStringList senderListFromJson(const QString &raw) {
    QStringList out;
    const QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
    if (!doc.isArray()) return out;
    for (const QJsonValue &value : doc.array()) {
        const QString sender = value.toString().trimmed();
        if (!sender.isEmpty() && !containsSender(out, sender)) out.append(sender);
    }
    return out;
}

QString senderListToJson(const QStringList &list) {
    QJsonArray arr;
    for (const QString &sender : list) {
        if (!sender.trimmed().isEmpty()) arr.append(sender.trimmed());
    }
    return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

QString nickFromPrefix(const QString &prefix) {
    const int bang = prefix.indexOf(QLatin1Char('!'));
    return bang > 0 ? prefix.left(bang) : prefix;
}

QString stripModePrefixes(QString nick) {
    while (!nick.isEmpty() && QStringLiteral("@+%~&").contains(nick.at(0))) {
        nick.remove(0, 1);
    }
    return nick;
}

QString timeLabelNow() {
    return QDateTime::currentDateTime().toString(QStringLiteral("hh:mm"));
}

} // namespace

TorChat::TorChat(QObject *parent)
    : QObject(parent) {
    m_nickname = generateAnonymousNickname();
    m_keepaliveTimer.setInterval(90000);
    connect(&m_keepaliveTimer, &QTimer::timeout, this, [this]() {
        if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
            sendRawLine(QStringLiteral("PING :mb-keepalive"));
        }
    });
    m_retryTimer.setSingleShot(true);
    connect(&m_retryTimer, &QTimer::timeout, this, [this]() {
        if (m_wantConnected) {
            attemptConnect();
        }
    });
    m_lockTimer.setSingleShot(true);
    connect(&m_lockTimer, &QTimer::timeout, this, [this]() { refreshLockState(); });
    // Device-level 7-day lock survives restart/vault deletion (desktop
    // semantics). Reading it is one small JSON file; the moderation
    // engine/asset are NOT loaded here (lazy, first Tor use only).
    refreshLockState();
    if (m_chatLocked) {
        m_stateText = QStringLiteral("Locked");
        m_statusDetail = trText("Group chat is locked until %1 because of %2.")
                             .arg(m_chatLockedUntilText, lockReasonText(m_chatLockedCategory));
    }
}

TorChat::~TorChat() {
    disconnectChat();
    if (m_torThread.joinable()) {
        m_torThread.detach();
    }
}

QStringList TorChat::participants() const {
    QStringList list(m_participants.begin(), m_participants.end());
    std::sort(list.begin(), list.end(),
              [](const QString &a, const QString &b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
    return list;
}

QString TorChat::generateAnonymousNickname() {
    static constexpr std::array<const char *, 16> kAdj = {
        "Calm", "Quiet", "Gentle", "Kind", "Warm", "Still", "Clear", "Soft",
        "Bright", "Brave", "Steady", "Mindful", "Serene", "Hopeful", "Peaceful", "Open"};
    static constexpr std::array<const char *, 16> kNoun = {
        "Owl", "Fern", "Pine", "River", "Breeze", "Meadow", "Cedar", "Cloud",
        "Wren", "Moss", "Brook", "Willow", "Star", "Harbor", "Lark", "Grove"};
    auto *rng = QRandomGenerator::global();
    const int a = rng->bounded(16);
    const int n = rng->bounded(16);
    const int num = 100 + rng->bounded(900);
    return QStringLiteral("%1%2%3").arg(QLatin1String(kAdj[a]), QLatin1String(kNoun[n]), QString::number(num));
}

QString TorChat::sanitizeOutgoingText(const QString &raw) {
    QString out;
    out.reserve(qMin(raw.size(), kMaxOutgoingChars));
    for (const QChar ch : raw) {
        out.append((ch == QLatin1Char('\r') || ch == QLatin1Char('\n') || ch == QChar(0)) ? QLatin1Char(' ') : ch);
        if (out.size() >= kMaxOutgoingChars) {
            break;
        }
    }
    return out.trimmed();
}

QString TorChat::fixedChannel() {
    return QStringLiteral("#moodboost-community");
}

void TorChat::setState(const QString &state, const QString &detail) {
    m_stateText = state;
    m_statusDetail = detail;
    emit changed();
}

void TorChat::appendMessage(const QString &kind, const QString &sender, const QString &content) {
    m_messages.append(QVariantMap{
        {QStringLiteral("kind"), kind},
        {QStringLiteral("sender"), sender},
        {QStringLiteral("content"), content},
        {QStringLiteral("time"), timeLabelNow()},
    });
    while (m_messages.size() > kMaxHistoryMessages) {
        m_messages.removeFirst();
    }
    emit changed();
}

void TorChat::emitSystem(const QString &text) {
    appendMessage(QStringLiteral("system"), QString(), text);
}

// ---- Tor runtime (libtor.so tor_main on a thread) ------------------------

void TorChat::ensureTorThreadStarted() {
    if (m_torThreadRunning.load() || m_torStartTried) {
        return;
    }
    m_torStartTried = true;

#ifdef Q_OS_ANDROID
    const QString baseDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/tor");
    const QString dataDir = baseDir + QStringLiteral("/data");
    QDir().mkpath(dataDir);

    const QString torrcPath = baseDir + QStringLiteral("/torrc");
    const QString torrc = QStringLiteral(
                              "ClientOnly 1\n"
                              "SocksPort %3:%4\n"
                              "DataDirectory %1\n"
                              "AvoidDiskWrites 1\n"
                              "Log notice file %2\n")
                              .arg(dataDir, dataDir + QStringLiteral("/tor.log"), m_socksHost,
                                   QString::number(m_socksPort));
    QFile torrcFile(torrcPath);
    if (torrcFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        torrcFile.write(torrc.toUtf8());
        torrcFile.close();
    }

    void *handle = dlopen("libtor.so", RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const char *err = dlerror();
        setState(QStringLiteral("Error"),
                 QStringLiteral("Could not load the bundled Tor library (%1).").arg(err ? err : "unknown error"));
        return;
    }
    using TorMainFn = int (*)(int, char **);
    auto *torMain = reinterpret_cast<TorMainFn>(dlsym(handle, "tor_main"));
    if (!torMain) {
        dlclose(handle);
        setState(QStringLiteral("Error"), QStringLiteral("Bundled Tor library is missing its tor_main entry point."));
        return;
    }

    m_torArgsStorage = {"tor", "-f", torrcPath.toStdString()};
    std::vector<char *> argv;
    argv.reserve(m_torArgsStorage.size());
    for (std::string &s : m_torArgsStorage) {
        argv.push_back(s.data());
    }
    const int argc = static_cast<int>(argv.size());
    setState(QStringLiteral("Starting Tor"),
             QStringLiteral("Tor is starting on this device (bundled, in-process). First bootstrap can take a minute…"));
    m_torThreadRunning.store(true);
    m_torThread = std::thread([this, torMain, argc, argv]() mutable {
        torMain(argc, argv.data());
        m_torThreadRunning.store(false);
    });
    m_torThread.detach();
#else
    setState(QStringLiteral("Error"), QStringLiteral("Bundled Tor is available in the Android build only."));
#endif
}

// ---- Connection flow ------------------------------------------------------

void TorChat::startTorAndConnect() {
    refreshLockState();
    if (m_chatLocked) {
        m_wantConnected = false;
        setState(QStringLiteral("Locked"),
                 trText("Group chat is locked until %1 because of %2.")
                     .arg(m_chatLockedUntilText, lockReasonText(m_chatLockedCategory))
                     + QLatin1Char(' ')
                     + trText("Messages with abuse, sexual content, threats or spam aren't sent, and sending one locks group chat for 7 days. You can still use everything else in Moodboost. This lock stays even after restarting Moodboost or deleting this journal."));
        return;
    }
    if (!m_torChatEnabled) {
        m_wantConnected = false;
        setState(QStringLiteral("Stopped"),
                 trText("Anonymous group chat is turned off in Tor settings."));
        return;
    }
    // Lazy moderation load on first Tor use (never app startup). Fail
    // closed like desktop: no engine, no chat.
    if (!ensureModerationEngine()) {
        m_wantConnected = false;
        setModerationNotice(
            trText("Local moderation couldn't check a message, so group chat stays off for now."),
            false);
        setState(QStringLiteral("Error"), m_moderationNoticeText);
        return;
    }
    m_wantConnected = true;
    m_attempts = 0;
    m_messages.clear();
    m_participants.clear();
    if (m_nickname.isEmpty()) {
        m_nickname = generateAnonymousNickname();
    }
    ensureTorThreadStarted();
    if (m_stateText == QStringLiteral("Error")) {
        m_wantConnected = false;
        return;
    }
    setState(QStringLiteral("Connecting"),
             QStringLiteral("Bootstrapping Tor circuits, then connecting to the onion relay…"));
    scheduleAttempt();
}

void TorChat::scheduleAttempt() {
    if (!m_wantConnected) {
        return;
    }
    if (m_attempts >= kMaxAttempts) {
        m_wantConnected = false;
        setState(QStringLiteral("Error"),
                 QStringLiteral("Tor did not finish bootstrapping/connecting in time. "
                                "Check your network (some Wi-Fi/captive portals block Tor), then try again."));
        emitSystem(QStringLiteral("Could not connect via Tor. Network blocked Tor, or bootstrap timed out."));
        return;
    }
    m_retryTimer.start(m_attempts == 0 ? 1200 : kRetryDelayMs);
}

void TorChat::attemptConnect() {
    if (!m_wantConnected) {
        return;
    }
    ++m_attempts;
    cleanupSocket();
    m_readBuffer.clear();
    m_joinSent = false;
    m_receivingNames = false;
    m_lastRelayError.clear();

    auto *sock = new QTcpSocket(this);
    QNetworkProxy proxy(QNetworkProxy::Socks5Proxy, m_socksHost,
                        static_cast<quint16>(m_socksPort));
    proxy.setCapabilities(QNetworkProxy::TunnelingCapability | QNetworkProxy::HostNameLookupCapability);
    sock->setProxy(proxy);
    m_socket = sock;

    connect(sock, &QTcpSocket::connected, this, [this]() {
        setState(QStringLiteral("Registering"),
                 QStringLiteral("Tor circuit established. Joining %1 as %2…").arg(m_channel, m_nickname));
        sendRawLine(QStringLiteral("NICK %1").arg(m_nickname));
        sendRawLine(QStringLiteral("USER mb 0 * :Moodboost Anonymous"));
        m_keepaliveTimer.start();
    });
    connect(sock, &QTcpSocket::readyRead, this, [this]() {
        if (!m_socket) {
            return;
        }
        m_readBuffer.append(m_socket->readAll());
        while (true) {
            const int idx = m_readBuffer.indexOf('\n');
            if (idx < 0) {
                break;
            }
            QByteArray line = m_readBuffer.left(idx);
            m_readBuffer.remove(0, idx + 1);
            if (line.endsWith('\r')) {
                line.chop(1);
            }
            if (!line.isEmpty()) {
                processIrcLine(QString::fromUtf8(line));
            }
        }
    });
    connect(sock, &QAbstractSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        m_keepaliveTimer.stop();
        if (!m_wantConnected) {
            return;
        }
        if (joined()) {
            setState(QStringLiteral("Error"),
                     QStringLiteral("Tor connection dropped: %1").arg(m_socket ? m_socket->errorString() : m_lastRelayError));
            emitSystem(QStringLiteral("Connection dropped. Tap Start to reconnect."));
            m_wantConnected = false;
            return;
        }
        scheduleAttempt();
    });
    connect(sock, &QTcpSocket::disconnected, this, [this]() {
        m_keepaliveTimer.stop();
        if (m_wantConnected && !joined()) {
            scheduleAttempt();
        }
    });

    setState(QStringLiteral("Connecting"),
             QStringLiteral("Bootstrapping Tor / connecting (attempt %1)…").arg(m_attempts));
    sock->connectToHost(m_onionHost, static_cast<quint16>(m_onionPort));
    sock->setSocketOption(QAbstractSocket::LowDelayOption, 1);
}

void TorChat::disconnectChat() {
    m_wantConnected = false;
    m_retryTimer.stop();
    m_keepaliveTimer.stop();
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
        sendRawLine(QStringLiteral("QUIT :Moodboost anonymous session ended"));
        m_socket->flush();
    }
    cleanupSocket();
    m_readBuffer.clear();
    m_participants.clear();
    m_messages.clear();
    m_joinSent = false;
    m_moderationNoticeText.clear();
    releaseModerationEngine(); // return ~1.3 MB model RAM between sessions
    refreshLockState();
    if (m_chatLocked) {
        setState(QStringLiteral("Locked"),
                 trText("Group chat is locked until %1 because of %2.")
                     .arg(m_chatLockedUntilText, lockReasonText(m_chatLockedCategory)));
        return;
    }
    setState(QStringLiteral("Stopped"),
             torRunning() ? QStringLiteral("Disconnected from chat. Tor stays running on-device until the app closes.")
                          : QStringLiteral("Tor is off. Tap below to start it on this device and join anonymously."));
}

bool TorChat::sendMessage(const QString &text) {
    refreshLockState();
    if (m_chatLocked) {
        setModerationNotice(
            trText("Group chat is locked until %1 because of %2.")
                .arg(m_chatLockedUntilText, lockReasonText(m_chatLockedCategory)),
            false);
        return false;
    }
    if (!m_socket || !joined()) {
        return false;
    }
    const QString clean = sanitizeOutgoingText(text);
    if (clean.isEmpty()) {
        return false;
    }
    if (!ensureModerationEngine()) {
        setModerationNotice(trText("This message couldn't be checked, so it wasn't sent."), true);
        return false;
    }
    const ModerationOutcome outcome = moderateText(clean);
    if (!outcome.checked) {
        setModerationNotice(trText("This message couldn't be checked, so it wasn't sent."), true);
        return false;
    }
    if (outcome.action == 2) { // Block
        // Contact info is blocked with a notice only: never a chat lock.
        if (outcome.reason.startsWith(QLatin1String("contact_"))) {
            setModerationNotice(
                trText("You can't share links, phone numbers, or e-mail addresses in anonymous chat. Your message wasn't sent."),
                true);
            return false;
        }
        imposeChatLock(outcome.reason == QLatin1String("spam") ? QStringLiteral("spam")
                                                                : QStringLiteral("harmful"));
        return false;
    }
    if (outcome.action == 1) { // Nudge (>= 0.45): not sent, rephrase
        setModerationNotice(
            trText("This message wasn't sent because it may be hurtful or spam. Try rephrasing it."),
            true);
        return false;
    }
    m_moderationNoticeText.clear();
    sendRawLine(QStringLiteral("PRIVMSG %1 :%2").arg(m_channel, clean));
    appendMessage(QStringLiteral("self"), m_nickname, clean);
    if (m_draftText == text || m_draftText == clean) {
        clearDraft();
    }
    m_statusDetail = connectedDetail();
    emit changed();
    emit moderationStateChanged();
    return true;
}

void TorChat::rotateNickname() {
    const QString next = generateAnonymousNickname();
    if (m_socket && (joined() || m_stateText == QStringLiteral("Registering"))) {
        sendRawLine(QStringLiteral("NICK %1").arg(next));
        if (m_stateText == QStringLiteral("Registering")) {
            m_nickname = next;
            emit changed();
        }
    } else {
        m_nickname = next;
        emit changed();
    }
}

void TorChat::cleanupSocket() {
    if (!m_socket) {
        return;
    }
    m_socket->disconnect(this);
    m_socket->abort();
    m_socket->deleteLater();
    m_socket = nullptr;
}

void TorChat::sendRawLine(const QString &line) {
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState) {
        return;
    }
    QByteArray payload = line.toUtf8();
    payload.append("\r\n");
    m_socket->write(payload);
}

// ---- IRC handling (ported from desktop TorChatService) --------------------

void TorChat::processIrcLine(const QString &line) {
    int pos = 0;
    const int len = line.size();
    QString prefix;
    if (pos < len && line.at(pos) == QLatin1Char(':')) {
        const int sp = line.indexOf(QLatin1Char(' '), pos);
        if (sp < 0) {
            return;
        }
        prefix = line.mid(pos + 1, sp - pos - 1);
        pos = sp + 1;
        while (pos < len && line.at(pos) == QLatin1Char(' ')) {
            ++pos;
        }
    }
    QString command;
    {
        const int sp = line.indexOf(QLatin1Char(' '), pos);
        if (sp < 0) {
            command = line.mid(pos).toUpper();
            pos = len;
        } else {
            command = line.mid(pos, sp - pos).toUpper();
            pos = sp + 1;
        }
    }
    QStringList params;
    while (pos < len) {
        while (pos < len && line.at(pos) == QLatin1Char(' ')) {
            ++pos;
        }
        if (pos >= len) {
            break;
        }
        if (line.at(pos) == QLatin1Char(':')) {
            params.append(line.mid(pos + 1));
            break;
        }
        const int sp = line.indexOf(QLatin1Char(' '), pos);
        if (sp < 0) {
            params.append(line.mid(pos));
            break;
        }
        params.append(line.mid(pos, sp - pos));
        pos = sp + 1;
    }

    if (command == QLatin1String("PING")) {
        sendRawLine(QStringLiteral("PONG :%1").arg(params.isEmpty() ? QStringLiteral("keepalive") : params.last()));
        return;
    }
    if (command == QLatin1String("ERROR")) {
        m_lastRelayError = params.isEmpty() ? QStringLiteral("Relay closed the connection.") : params.last();
        emitSystem(QStringLiteral("Relay error: %1").arg(m_lastRelayError));
        return;
    }
    if (command == QLatin1String("001") || command == QLatin1String("376") || command == QLatin1String("422")) {
        if (command == QLatin1String("001") && !params.isEmpty() && !params.first().isEmpty()
            && m_nickname != params.first()) {
            m_nickname = params.first();
            emit changed();
        }
        if (!m_joinSent) {
            m_joinSent = true;
            sendRawLine(QStringLiteral("JOIN %1").arg(m_channel));
        }
        return;
    }
    if (command == QLatin1String("433")) {
        if (m_nickRetries < 5) {
            ++m_nickRetries;
            m_nickname = generateAnonymousNickname();
            emit changed();
            sendRawLine(QStringLiteral("NICK %1").arg(m_nickname));
        } else {
            setState(QStringLiteral("Error"), QStringLiteral("Could not claim an anonymous nickname after retries."));
            m_wantConnected = false;
        }
        return;
    }

    const QString channel = m_channel;

    if (command == QLatin1String("JOIN")) {
        const QString who = nickFromPrefix(prefix);
        if (params.isEmpty() || params.first().compare(channel, Qt::CaseInsensitive) != 0) {
            return;
        }
        m_participants.insert(who);
        if (who.compare(m_nickname, Qt::CaseInsensitive) == 0) {
            setState(QStringLiteral("Joined"), connectedDetail());
            emitSystem(QStringLiteral("Auto-joined %1 anonymously as %2.").arg(channel, m_nickname));
        } else {
            emitSystem(QStringLiteral("%1 joined.").arg(who));
        }
        emit changed();
        return;
    }
    if (command == QLatin1String("353") && params.size() >= 4) {
        if (params[2].compare(channel, Qt::CaseInsensitive) != 0) {
            return;
        }
        if (!m_receivingNames) {
            m_receivingNames = true;
            m_participants.clear();
        }
        for (const QString &raw : params[3].split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            const QString clean = stripModePrefixes(raw);
            if (!clean.isEmpty()) {
                m_participants.insert(clean);
            }
        }
        emit changed();
        return;
    }
    if (command == QLatin1String("366")) {
        m_receivingNames = false;
        m_participants.insert(m_nickname);
        emit changed();
        return;
    }
    if ((command == QLatin1String("PART") || command == QLatin1String("QUIT")) && !params.isEmpty()) {
        const QString who = nickFromPrefix(prefix);
        if (m_participants.remove(who) > 0) {
            emitSystem(QStringLiteral("%1 left.").arg(who));
            emit changed();
        }
        return;
    }
    if (command == QLatin1String("NICK") && !params.isEmpty()) {
        const QString oldNick = nickFromPrefix(prefix);
        const QString newNick = params.first();
        if (oldNick.compare(m_nickname, Qt::CaseInsensitive) == 0) {
            m_participants.remove(m_nickname);
            m_nickname = newNick;
            m_participants.insert(m_nickname);
            emitSystem(QStringLiteral("Your alias is now %1.").arg(newNick));
        } else if (m_participants.remove(oldNick) > 0) {
            m_participants.insert(newNick);
            emitSystem(QStringLiteral("%1 is now %2.").arg(oldNick, newNick));
        }
        emit changed();
        return;
    }
    if (command == QLatin1String("PRIVMSG") && params.size() >= 2) {
        if (params[0].compare(channel, Qt::CaseInsensitive) != 0) {
            return; // fixed group channel only, no DMs
        }
        const QString sender = nickFromPrefix(prefix);
        QString body = params[1];
        if (body.startsWith(QStringLiteral("\x01""ACTION ")) && body.endsWith(QLatin1Char('\x01'))) {
            body = QStringLiteral("* %1 %2").arg(sender, body.mid(8, body.size() - 9));
        } else if (body.startsWith(QLatin1Char('\x01'))) {
            return; // ignore CTCP probes
        }
        const QString displaySender = sender.isEmpty() ? QStringLiteral("Anonymous") : sender;
        // Desktop semantics: muted/blocked senders are dropped silently.
        if (isSenderBlocked(displaySender) || isSenderMuted(displaySender)) {
            return;
        }
        if (m_chatLocked) {
            return;
        }
        const ModerationOutcome outcome = moderateText(body);
        if (!outcome.checked) {
            appendHidden(displaySender,
                         trText("A message was hidden because it couldn't be checked."));
            return;
        }
        if (outcome.action == 2) { // Block
            appendHidden(displaySender,
                         outcome.reason.startsWith(QLatin1String("contact_"))
                             ? trText("A message was hidden because links and phone numbers can't be shared in anonymous chat.")
                             : trText("A message was hidden by local moderation."));
            return;
        }
        if (outcome.action == 1) { // Nudge
            appendHidden(displaySender,
                         trText("A message was hidden because it may break the group chat rules."));
            return;
        }
        appendMessage(QStringLiteral("peer"), displaySender, body);
        return;
    }
    if (command == QLatin1String("404") || command == QLatin1String("471") || command == QLatin1String("473")
        || command == QLatin1String("474") || command == QLatin1String("475")) {
        emitSystem(QStringLiteral("Relay notice: %1").arg(params.isEmpty() ? QStringLiteral("Channel restricted.") : params.last()));
    }
}

// ---- ChatGuard moderation / lock / lists / draft / settings ---------------
// Desktop TorChatBridge + ChatModerationLockStore semantics, synchronous
// Stage 1 only. No message content is logged or persisted anywhere here;
// the lock file holds until_ms + category only, sender lists hold nicks.

QString TorChat::connectedDetail() const {
    return QStringLiteral("Connected anonymously over Tor to %1 as %2").arg(m_channel, m_nickname);
}

void TorChat::appendHidden(const QString &sender, const QString &placeholder) {
    // kind "hidden" matches desktop TorChatMessage::Kind::Hidden /
    // kindName "hidden"; sender is retained so a future UI can offer
    // mute/block from the placeholder like desktop. Current Android QML
    // renders non-system kinds as a bubble, so the placeholder text is
    // visible unchanged (see NOTES.md QML surface gaps).
    appendMessage(QStringLiteral("hidden"), sender, placeholder);
}

bool TorChat::ensureModerationEngine() {
    if (m_engine) {
        return true;
    }
    QFile file(m_moderationAssetPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray bytes = file.readAll();
    if (bytes.isEmpty()) {
        return false;
    }
    moodboost::chatguard::ModerationEngineOptions options;
    options.useDefaultBlocklist = true;
    const auto *raw = reinterpret_cast<const std::byte *>(bytes.constData());
    auto loaded = moodboost::chatguard::ModerationEngine::loadFromBytes(
        std::span<const std::byte>(raw, static_cast<std::size_t>(bytes.size())), options);
    if (!loaded.has_value()) {
        return false;
    }
    m_engine = std::make_unique<moodboost::chatguard::ModerationEngine>(std::move(*loaded));
    emit moderationStateChanged();
    return true;
}

void TorChat::releaseModerationEngine() {
    if (!m_engine) {
        return;
    }
    m_engine->releaseScratch();
    m_engine.reset();
    emit moderationStateChanged();
}

TorChat::ModerationOutcome TorChat::moderateText(const QString &text) {
    // Synchronous by design: preserves sendMessage()'s bool contract with
    // the existing QML (input cleared only when actually sent) and keeps
    // incoming order. Stage 1 on <=400 chars is a sub-ms-to-few-ms linear
    // pass (see NOTES.md); clean messages cost exactly one pass.
    if (!m_engine) {
        return {};
    }
    m_moderationBusy = true;
    emit moderationStateChanged();
    const moodboost::chatguard::ModerationResult result = m_engine->moderate(text);
    m_moderationBusy = false;
    emit moderationStateChanged();
    return ModerationOutcome{true, static_cast<int>(result.action), result.reason};
}

void TorChat::setModerationNotice(const QString &text, bool alsoSystemMessage) {
    m_moderationNoticeText = text;
    // Surface through statusDetail (existing QML) without touching
    // stateText, so joined()/busy() derivation is unaffected.
    m_statusDetail = text;
    emit changed();
    emit moderationStateChanged();
    if (alsoSystemMessage && !text.isEmpty()) {
        emitSystem(text);
    }
}

void TorChat::dismissModerationNotice() {
    if (m_moderationNoticeText.isEmpty()) {
        return;
    }
    m_moderationNoticeText.clear();
    if (joined()) {
        m_statusDetail = connectedDetail();
    }
    emit changed();
    emit moderationStateChanged();
}

QString TorChat::lockFilePath() const {
    const QString dir = m_lockDirOverride.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        : m_lockDirOverride;
    return QDir(dir).filePath(QStringLiteral("chat_moderation_lock.json"));
}

void TorChat::refreshLockState() {
    qint64 untilMs = 0;
    QString category;
    QFile file(lockFilePath());
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        if (doc.isObject()) {
            const QJsonObject obj = doc.object();
            untilMs = obj.value(QStringLiteral("until_ms")).toInteger(0);
            category = obj.value(QStringLiteral("category")).toString().trimmed().toLower();
            if (untilMs <= 0 || !isValidLockCategoryKey(category)) {
                untilMs = 0;
                category.clear();
            }
        }
    }
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const bool active = untilMs > nowMs && isValidLockCategoryKey(category);
    if (untilMs > 0 && untilMs <= nowMs) {
        QFile::remove(lockFilePath());
    }
    const bool wasLocked = m_chatLocked;
    m_chatLocked = active;
    m_chatLockedUntilMs = active ? untilMs : 0;
    m_chatLockedCategory = active ? category : QString();
    m_chatLockedUntilText = active
        ? QLocale().toString(QDateTime::fromMSecsSinceEpoch(untilMs), QLocale::ShortFormat)
        : QString();
    m_lockTimer.stop();
    if (active) {
        const qint64 remaining = untilMs - nowMs;
        m_lockTimer.start(static_cast<int>(std::clamp<qint64>(remaining, 250, 0x7fffffff)));
    }
    if (active && (m_stateText == QStringLiteral("Stopped")
                   || m_stateText == QStringLiteral("Error"))) {
        m_stateText = QStringLiteral("Locked");
        m_statusDetail = trText("Group chat is locked until %1 because of %2.")
                             .arg(m_chatLockedUntilText, lockReasonText(m_chatLockedCategory));
        emit changed();
    } else if (!active && wasLocked && m_stateText == QStringLiteral("Locked")) {
        setState(QStringLiteral("Stopped"),
                 QStringLiteral("Tor is off. Tap below to start it on this device and join anonymously."));
    }
    emit moderationStateChanged();
}

void TorChat::imposeChatLock(const QString &categoryKey) {
    QString key = categoryKey.trimmed().toLower();
    if (!isValidLockCategoryKey(key)) {
        key = QStringLiteral("harmful");
    }
    const qint64 untilMs = QDateTime::currentMSecsSinceEpoch() + kLockDurationMs;
    const QString path = lockFilePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QJsonObject obj;
    obj.insert(QStringLiteral("until_ms"), untilMs);
    obj.insert(QStringLiteral("category"), key);
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
        (void)file.commit();
    }
    // Desktop imposeChatLock: disconnect, clear transcript, notice cleared,
    // lock state refreshed. In-memory lock applies even if the file write
    // failed (fail-closed for this session).
    m_wantConnected = false;
    m_retryTimer.stop();
    m_keepaliveTimer.stop();
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
        sendRawLine(QStringLiteral("QUIT :Moodboost anonymous session ended"));
        m_socket->flush();
    }
    cleanupSocket();
    m_readBuffer.clear();
    m_participants.clear();
    m_messages.clear();
    m_joinSent = false;
    m_moderationNoticeText.clear();
    releaseModerationEngine();
    m_chatLocked = true;
    m_chatLockedUntilMs = untilMs;
    m_chatLockedCategory = key;
    refreshLockState();
    if (!m_chatLocked) { // file write failed: keep session lock
        m_chatLocked = true;
        m_chatLockedUntilMs = untilMs;
        m_chatLockedCategory = key;
        m_chatLockedUntilText = QLocale().toString(
            QDateTime::fromMSecsSinceEpoch(untilMs), QLocale::ShortFormat);
    }
    setState(QStringLiteral("Locked"),
             trText("Group chat is locked until %1 because of %2.")
                 .arg(m_chatLockedUntilText, lockReasonText(m_chatLockedCategory))
                 + QLatin1Char(' ')
                 + trText("Messages with abuse, sexual content, threats or spam aren't sent, and sending one locks group chat for 7 days. You can still use everything else in Moodboost. This lock stays even after restarting Moodboost or deleting this journal."));
    emit moderationStateChanged();
}

void TorChat::clearMessages() {
    m_messages.clear();
    emit changed();
}

void TorChat::clearForLock() {
    m_wantConnected = false;
    m_retryTimer.stop();
    m_keepaliveTimer.stop();
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
        sendRawLine(QStringLiteral("QUIT :Moodboost anonymous session ended"));
        m_socket->flush();
    }
    cleanupSocket();
    m_readBuffer.clear();
    m_participants.clear();
    m_messages.clear();
    m_joinSent = false;
    m_moderationNoticeText.clear();
    // Desktop clearForLock drops RAM sender lists; they reload from
    // settings on next unlock via refreshPersistedState().
    m_mutedSenders.clear();
    m_blockedSenders.clear();
    releaseModerationEngine();
    refreshLockState();
    if (m_chatLocked) {
        setState(QStringLiteral("Locked"),
                 trText("Group chat is locked until %1 because of %2.")
                     .arg(m_chatLockedUntilText, lockReasonText(m_chatLockedCategory)));
    } else {
        setState(QStringLiteral("Stopped"),
                 torRunning() ? QStringLiteral("Disconnected from chat. Tor stays running on-device until the app closes.")
                              : QStringLiteral("Tor is off. Tap below to start it on this device and join anonymously."));
    }
    emit localBlockStateChanged();
    emit moderationStateChanged();
}

// ---- Sender lists ----------------------------------------------------------

bool TorChat::isSenderMuted(const QString &sender) const {
    return containsSender(m_mutedSenders, sender);
}

bool TorChat::isSenderBlocked(const QString &sender) const {
    return containsSender(m_blockedSenders, sender);
}

void TorChat::muteSender(const QString &sender) {
    const QString clean = sender.trimmed();
    if (clean.isEmpty() || clean.compare(m_nickname, Qt::CaseInsensitive) == 0) return;
    if (!addSender(m_mutedSenders, clean)) return;
    saveSenderLists();
    emit localBlockStateChanged();
}

void TorChat::unmuteSender(const QString &sender) {
    if (!removeSender(m_mutedSenders, sender)) return;
    saveSenderLists();
    emit localBlockStateChanged();
}

void TorChat::blockSender(const QString &sender) {
    const QString clean = sender.trimmed();
    if (clean.isEmpty() || clean.compare(m_nickname, Qt::CaseInsensitive) == 0) return;
    if (!addSender(m_blockedSenders, clean)) return;
    saveSenderLists();
    removeMessagesFromSender(clean);
    // Blocked participants stay in the participants list (desktop) so
    // unblock remains reachable; their messages are dropped/hidden.
    emit localBlockStateChanged();
}

void TorChat::unblockSender(const QString &sender) {
    if (!removeSender(m_blockedSenders, sender)) return;
    saveSenderLists();
    emit localBlockStateChanged();
}

void TorChat::removeMessagesFromSender(const QString &sender) {
    if (sender.trimmed().isEmpty()) return;
    QVariantList kept;
    kept.reserve(m_messages.size());
    bool removed = false;
    for (const QVariant &entry : m_messages) {
        const QVariantMap map = entry.toMap();
        const QString kind = map.value(QStringLiteral("kind")).toString();
        const bool removable = kind == QLatin1String("peer") || kind == QLatin1String("hidden");
        if (removable
            && map.value(QStringLiteral("sender")).toString().compare(sender, Qt::CaseInsensitive) == 0) {
            removed = true;
            continue;
        }
        kept.append(entry);
    }
    if (!removed) return;
    m_messages = kept;
    emit changed();
}

void TorChat::saveSenderLists() {
    storeSetting(QStringLiteral("tor_chat_muted_senders"), senderListToJson(m_mutedSenders));
    storeSetting(QStringLiteral("tor_chat_blocked_senders"), senderListToJson(m_blockedSenders));
}

// ---- Draft -----------------------------------------------------------------

void TorChat::setDraftText(const QString &text) {
    const QString clean = text.left(kMaxOutgoingChars);
    if (m_draftText == clean) return;
    m_draftText = clean;
    storeSetting(QStringLiteral("draft_tor_chat"), m_draftText);
    emit draftTextChanged();
}

void TorChat::clearDraft() {
    if (m_draftText.isEmpty()) return;
    m_draftText.clear();
    storeSetting(QStringLiteral("draft_tor_chat"), QString());
    emit draftTextChanged();
}

// ---- Tor settings ----------------------------------------------------------

bool TorChat::isValidOnionHost(const QString &host) {
    // Desktop TorChatService::isValidOnionHost: Tor v3 onion only.
    static const QRegularExpression kOnionV3Re(
        QStringLiteral(R"(^(?:[a-z0-9-]+\.)*[a-z2-7]{56}\.onion$)"));
    return kOnionV3Re.match(host.trimmed().toLower()).hasMatch();
}

void TorChat::setTorChatEnabled(bool enabled) {
    if (m_torChatEnabled == enabled) return;
    m_torChatEnabled = enabled;
    storeSetting(QStringLiteral("tor_chat_enabled"), enabled ? QStringLiteral("true") : QStringLiteral("false"));
    if (!enabled && (joined() || busy())) {
        disconnectChat();
    }
    emit torSettingsChanged();
}

void TorChat::setChannel(const QString &channel) {
    QString clean = channel.trimmed().toLower();
    if (!clean.isEmpty() && !clean.startsWith(QLatin1Char('#'))) {
        clean.prepend(QLatin1Char('#'));
    }
    static const QRegularExpression kChannelRe(QStringLiteral(R"(^#[^\s,]{1,49}$)"));
    if (!kChannelRe.match(clean).hasMatch() || m_channel == clean) return;
    m_channel = clean;
    storeSetting(QStringLiteral("tor_chat_channel"), m_channel);
    emit torSettingsChanged();
}

void TorChat::setOnionHost(const QString &host) {
    const QString clean = host.trimmed().toLower();
    if (!isValidOnionHost(clean) || m_onionHost == clean) return;
    m_onionHost = clean;
    storeSetting(QStringLiteral("tor_onion_host"), m_onionHost);
    emit torSettingsChanged();
}

void TorChat::setOnionPort(int port) {
    const int clean = std::clamp(port, 1, 65535);
    if (m_onionPort == clean) return;
    m_onionPort = clean;
    storeSetting(QStringLiteral("tor_onion_port"), QString::number(m_onionPort));
    emit torSettingsChanged();
}

void TorChat::setSocksHost(const QString &host) {
    // Bundled Tor listens on loopback only; refuse anything else so chat
    // can never be pointed at a clearnet/remote SOCKS proxy by a setting.
    QString clean = host.trimmed().toLower();
    if (clean == QLatin1String("localhost")) clean = QStringLiteral("127.0.0.1");
    if (clean != QLatin1String("127.0.0.1") || m_socksHost == clean) return;
    m_socksHost = clean;
    storeSetting(QStringLiteral("tor_socks_host"), m_socksHost);
    emit torSettingsChanged();
}

void TorChat::setSocksPort(int port) {
    const int clean = std::clamp(port, 1, 65535);
    if (m_socksPort == clean) return;
    m_socksPort = clean;
    storeSetting(QStringLiteral("tor_socks_port"), QString::number(m_socksPort));
    emit torSettingsChanged();
}

void TorChat::resetTorSettings() {
    // Relay/channel/socks back to the shared defaults; torChatEnabled and
    // sender lists/draft are untouched.
    m_channel = fixedChannel();
    m_onionHost = QString::fromLatin1(kOnionHost);
    m_onionPort = kOnionPort;
    m_socksHost = QStringLiteral("127.0.0.1");
    m_socksPort = 9050;
    storeSetting(QStringLiteral("tor_chat_channel"), m_channel);
    storeSetting(QStringLiteral("tor_onion_host"), m_onionHost);
    storeSetting(QStringLiteral("tor_onion_port"), QString::number(m_onionPort));
    storeSetting(QStringLiteral("tor_socks_host"), m_socksHost);
    storeSetting(QStringLiteral("tor_socks_port"), QString::number(m_socksPort));
    emit torSettingsChanged();
}

// ---- Persistence wiring ----------------------------------------------------

QString TorChat::settingValue(const QString &key, const QString &fallback) const {
    return m_settingsGetter ? m_settingsGetter(key, fallback) : fallback;
}

void TorChat::storeSetting(const QString &key, const QString &value) {
    if (m_settingsSetter) {
        (void)m_settingsSetter(key, value);
    }
}

void TorChat::setSettingsAccessors(SettingsGetter getter, SettingsSetter setter) {
    m_settingsGetter = std::move(getter);
    m_settingsSetter = std::move(setter);
    if (m_settingsGetter) {
        loadPersistedListsAndSettings();
    }
}

void TorChat::refreshPersistedState() {
    refreshLockState();
    if (m_settingsGetter) {
        loadPersistedListsAndSettings();
    }
}

void TorChat::loadPersistedListsAndSettings() {
    m_mutedSenders = senderListFromJson(settingValue(QStringLiteral("tor_chat_muted_senders"), QString()));
    m_blockedSenders = senderListFromJson(settingValue(QStringLiteral("tor_chat_blocked_senders"), QString()));

    const QString enabledRaw = settingValue(QStringLiteral("tor_chat_enabled"), QString()).trimmed().toLower();
    if (!enabledRaw.isEmpty()) {
        m_torChatEnabled = enabledRaw == QLatin1String("true") || enabledRaw == QLatin1String("1");
    }
    QString host = settingValue(QStringLiteral("tor_onion_host"), QString::fromLatin1(kOnionHost)).trimmed().toLower();
    // Desktop auto-migration away from the previous SASL-only relay.
    if (host.isEmpty()
        || host == QLatin1String("dtlbunzs5b7s5sl775quwezleyeplxzicdoh3cnhm7feolxmkfd42nqd.onion")
        || !isValidOnionHost(host)) {
        host = QString::fromLatin1(kOnionHost);
    }
    m_onionHost = host;
    bool ok = false;
    const int onionPort = settingValue(QStringLiteral("tor_onion_port"), QString::number(kOnionPort)).toInt(&ok);
    m_onionPort = ok ? std::clamp(onionPort, 1, 65535) : kOnionPort;
    const int socksPort = settingValue(QStringLiteral("tor_socks_port"), QStringLiteral("9050")).toInt(&ok);
    m_socksPort = ok ? std::clamp(socksPort, 1, 65535) : 9050;
    QString socksHost = settingValue(QStringLiteral("tor_socks_host"), QStringLiteral("127.0.0.1")).trimmed().toLower();
    if (socksHost == QLatin1String("localhost")) socksHost = QStringLiteral("127.0.0.1");
    m_socksHost = socksHost == QLatin1String("127.0.0.1") ? socksHost : QStringLiteral("127.0.0.1");
    const QString channel = settingValue(QStringLiteral("tor_chat_channel"), fixedChannel());
    static const QRegularExpression kChannelRe(QStringLiteral(R"(^#[^\s,]{1,49}$)"));
    QString cleanChannel = channel.trimmed().toLower();
    if (!cleanChannel.startsWith(QLatin1Char('#'))) cleanChannel.prepend(QLatin1Char('#'));
    m_channel = kChannelRe.match(cleanChannel).hasMatch() ? cleanChannel : fixedChannel();

    const QString draft = settingValue(QStringLiteral("draft_tor_chat"), QString()).left(kMaxOutgoingChars);
    if (m_draftText != draft) {
        m_draftText = draft;
        emit draftTextChanged();
    }
    emit localBlockStateChanged();
    emit torSettingsChanged();
}

void TorChat::setLockStorageDirectoryForTesting(const QString &directory) {
    m_lockDirOverride = directory;
    refreshLockState();
}

void TorChat::setModerationAssetPathForTesting(const QString &path) {
    m_moderationAssetPath = path;
    releaseModerationEngine();
}

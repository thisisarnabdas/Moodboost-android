// SPDX-License-Identifier: GPL-3.0-or-later
#include "TorChat.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QNetworkProxy>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>
#include <array>
#include <cstring>

#ifdef Q_OS_ANDROID
#include <dlfcn.h>
#endif

namespace {

// Same fixed relay as the desktop app (CMake cache defaults there):
constexpr const char *kOnionHost = "oftcnet6xg6roj6d7id4y4cu6dchysacqj2ldgea73qzdagufflqxrid.onion";
constexpr quint16 kOnionPort = 6667;
constexpr int kMaxOutgoingChars = 400;
constexpr int kMaxAttempts = 40; // ~2 min of bootstrap retries
constexpr int kRetryDelayMs = 3000;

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
    while (m_messages.size() > 200) {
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
                              "SocksPort 127.0.0.1:9050\n"
                              "DataDirectory %1\n"
                              "AvoidDiskWrites 1\n"
                              "Log notice file %2\n")
                              .arg(dataDir, dataDir + QStringLiteral("/tor.log"));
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
    QNetworkProxy proxy(QNetworkProxy::Socks5Proxy, QStringLiteral("127.0.0.1"), 9050);
    proxy.setCapabilities(QNetworkProxy::TunnelingCapability | QNetworkProxy::HostNameLookupCapability);
    sock->setProxy(proxy);
    m_socket = sock;

    connect(sock, &QTcpSocket::connected, this, [this]() {
        setState(QStringLiteral("Registering"),
                 QStringLiteral("Tor circuit established. Joining %1 as %2…").arg(fixedChannel(), m_nickname));
        sendRawLine(QStringLiteral("NICK %1").arg(m_nickname));
        sendRawLine(QStringLiteral("USER mb 0 * :MoodBoost Anonymous"));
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
    sock->connectToHost(QString::fromLatin1(kOnionHost), kOnionPort);
    sock->setSocketOption(QAbstractSocket::LowDelayOption, 1);
}

void TorChat::disconnectChat() {
    m_wantConnected = false;
    m_retryTimer.stop();
    m_keepaliveTimer.stop();
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
        sendRawLine(QStringLiteral("QUIT :MoodBoost anonymous session ended"));
        m_socket->flush();
    }
    cleanupSocket();
    m_readBuffer.clear();
    m_participants.clear();
    m_messages.clear();
    m_joinSent = false;
    setState(QStringLiteral("Stopped"),
             torRunning() ? QStringLiteral("Disconnected from chat. Tor stays running on-device until the app closes.")
                          : QStringLiteral("Tor is off. Tap below to start it on this device and join anonymously."));
}

bool TorChat::sendMessage(const QString &text) {
    if (!m_socket || !joined()) {
        return false;
    }
    const QString clean = sanitizeOutgoingText(text);
    if (clean.isEmpty()) {
        return false;
    }
    sendRawLine(QStringLiteral("PRIVMSG %1 :%2").arg(fixedChannel(), clean));
    appendMessage(QStringLiteral("self"), m_nickname, clean);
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
            sendRawLine(QStringLiteral("JOIN %1").arg(fixedChannel()));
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

    const QString channel = fixedChannel();

    if (command == QLatin1String("JOIN")) {
        const QString who = nickFromPrefix(prefix);
        if (params.isEmpty() || params.first().compare(channel, Qt::CaseInsensitive) != 0) {
            return;
        }
        m_participants.insert(who);
        if (who.compare(m_nickname, Qt::CaseInsensitive) == 0) {
            setState(QStringLiteral("Joined"),
                     QStringLiteral("Connected anonymously over Tor to %1 as %2").arg(channel, m_nickname));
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
        appendMessage(QStringLiteral("peer"), sender.isEmpty() ? QStringLiteral("Anonymous") : sender, body);
        return;
    }
    if (command == QLatin1String("404") || command == QLatin1String("471") || command == QLatin1String("473")
        || command == QLatin1String("474") || command == QLatin1String("475")) {
        emitSystem(QStringLiteral("Relay notice: %1").arg(params.isEmpty() ? QStringLiteral("Channel restricted.") : params.last()));
    }
}

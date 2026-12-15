// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTcpSocket>
#include <QTimer>
#include <QVariantList>
#include <QVector>
#include <atomic>
#include <string>
#include <thread>

// Android Tor chat: in-process Tor (bundled libtor.so, tor_main on a
// thread) + the desktop app's IRC-over-SOCKS5h client logic, ported.
// Invariants kept from the desktop TorChatService:
//  - explicit opt-in only (nothing connects until startTorAndConnect())
//  - fail-closed: SOCKS5h with remote hostname lookup to a v3 .onion only
//  - ephemeral random nickname; messages/participants in RAM only,
//    cleared on disconnect and on vault lock (AppController calls us)
// Tor itself keeps running for the life of the process once started
// (tor_main has no clean in-process stop); Disconnect only leaves IRC.
class TorChat : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString stateText READ stateText NOTIFY changed)
    Q_PROPERTY(QString statusDetail READ statusDetail NOTIFY changed)
    Q_PROPERTY(bool joined READ joined NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool torRunning READ torRunning NOTIFY changed)
    Q_PROPERTY(QString nickname READ nickname NOTIFY changed)
    Q_PROPERTY(QStringList participants READ participants NOTIFY changed)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY changed)

public:
    explicit TorChat(QObject *parent = nullptr);
    ~TorChat() override;

    QString stateText() const { return m_stateText; }
    QString statusDetail() const { return m_statusDetail; }
    bool joined() const { return m_stateText == QStringLiteral("Joined"); }
    bool busy() const {
        return m_stateText == QStringLiteral("Starting Tor")
            || m_stateText == QStringLiteral("Connecting")
            || m_stateText == QStringLiteral("Registering");
    }
    bool torRunning() const { return m_torThreadRunning.load(); }
    QString nickname() const { return m_nickname; }
    QStringList participants() const;
    QVariantList messages() const { return m_messages; }

    Q_INVOKABLE void startTorAndConnect();
    Q_INVOKABLE void disconnectChat();
    Q_INVOKABLE bool sendMessage(const QString &text);
    Q_INVOKABLE void rotateNickname();

signals:
    void changed();

private:
    static QString generateAnonymousNickname();
    static QString sanitizeOutgoingText(const QString &raw);
    static QString fixedChannel();

    void setState(const QString &state, const QString &detail);
    void ensureTorThreadStarted();
    void scheduleAttempt();
    void attemptConnect();
    void cleanupSocket();
    void sendRawLine(const QString &line);
    void processIrcLine(const QString &line);
    void appendMessage(const QString &kind, const QString &sender, const QString &content);
    void emitSystem(const QString &text);

    // IRC socket slots are connected via lambdas in attemptConnect().

    QString m_stateText = QStringLiteral("Stopped");
    QString m_statusDetail = QStringLiteral("Tor is off. Tap below to start it on this device and join anonymously.");
    QString m_nickname;
    QVariantList m_messages;
    QSet<QString> m_participants;

    QTcpSocket *m_socket = nullptr;
    QByteArray m_readBuffer;
    QTimer m_retryTimer;
    QTimer m_keepaliveTimer;
    bool m_wantConnected = false;
    bool m_joinSent = false;
    bool m_receivingNames = false;
    int m_attempts = 0;
    int m_nickRetries = 0;
    QString m_lastRelayError;

    // libtor thread state (tor_main args must outlive the thread)
    std::atomic<bool> m_torThreadRunning{false};
    bool m_torStartTried = false;
    std::vector<std::string> m_torArgsStorage;
    std::thread m_torThread;
};

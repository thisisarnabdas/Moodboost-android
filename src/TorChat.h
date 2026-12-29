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
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace moodboost::chatguard {
class ModerationEngine;
}

// Android Tor chat: in-process Tor (bundled libtor.so, tor_main on a
// thread) + the desktop app's IRC-over-SOCKS5h client logic, ported.
// Invariants kept from the desktop TorChatService:
//  - explicit opt-in only (nothing connects until startTorAndConnect())
//  - fail-closed: SOCKS5h with remote hostname lookup to a v3 .onion only
//  - ephemeral random nickname; messages/participants in RAM only,
//    cleared on disconnect and on vault lock (AppController calls us)
// Tor itself keeps running for the life of the process once started
// (tor_main has no clean in-process stop); Disconnect only leaves IRC.
//
// Desktop-parity additions (slice B, no QML changes): every message, in
// and out, passes the local ChatGuard Stage 1 classifier (moderation/)
// before it is sent or displayed -- contact info is blocked with a notice
// only, a nudge (score >= 0.45) is not sent / hidden, a block
// (score >= 0.85, non-contact) imposes the desktop 7-day chat lock.
// The engine + its 1.28 MB asset load lazily on first Tor use
// (startTorAndConnect), never at app startup, and are released on
// disconnect/lock to return RAM on cheap Android devices. If the engine
// cannot load, chat stays off (fail-closed), matching desktop.
// The original QML API (stateText/statusDetail/joined/busy/torRunning/
// nickname/participants/messages + startTorAndConnect/disconnectChat/
// sendMessage/rotateNickname) is preserved exactly; everything below it
// is additive. Notices surface through statusDetail + a system message
// so the existing TorChatPage.qml shows them unchanged.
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
    // --- Additive desktop-parity API (TorChatBridge equivalents) ---
    Q_PROPERTY(bool moderationModelReady READ moderationModelReady NOTIFY moderationStateChanged)
    Q_PROPERTY(bool moderationBusy READ moderationBusy NOTIFY moderationStateChanged)
    Q_PROPERTY(bool chatLocked READ chatLocked NOTIFY moderationStateChanged)
    Q_PROPERTY(qint64 chatLockedUntilMs READ chatLockedUntilMs NOTIFY moderationStateChanged)
    Q_PROPERTY(QString chatLockedCategory READ chatLockedCategory NOTIFY moderationStateChanged)
    Q_PROPERTY(QString chatLockedUntilText READ chatLockedUntilText NOTIFY moderationStateChanged)
    Q_PROPERTY(QString moderationNoticeText READ moderationNoticeText NOTIFY moderationStateChanged)
    Q_PROPERTY(QStringList mutedSenders READ mutedSenders NOTIFY localBlockStateChanged)
    Q_PROPERTY(QStringList blockedSenders READ blockedSenders NOTIFY localBlockStateChanged)
    Q_PROPERTY(QString draftText READ draftText WRITE setDraftText NOTIFY draftTextChanged)
    Q_PROPERTY(bool torChatEnabled READ torChatEnabled WRITE setTorChatEnabled NOTIFY torSettingsChanged)
    Q_PROPERTY(QString channel READ channel WRITE setChannel NOTIFY torSettingsChanged)
    Q_PROPERTY(QString onionHost READ onionHost WRITE setOnionHost NOTIFY torSettingsChanged)
    Q_PROPERTY(int onionPort READ onionPort WRITE setOnionPort NOTIFY torSettingsChanged)
    Q_PROPERTY(QString socksHost READ socksHost WRITE setSocksHost NOTIFY torSettingsChanged)
    Q_PROPERTY(int socksPort READ socksPort WRITE setSocksPort NOTIFY torSettingsChanged)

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

    // --- Additive API ---
    bool moderationModelReady() const { return m_engine != nullptr; }
    bool moderationBusy() const { return m_moderationBusy; }
    bool chatLocked() const { return m_chatLocked; }
    qint64 chatLockedUntilMs() const { return m_chatLockedUntilMs; }
    QString chatLockedCategory() const { return m_chatLockedCategory; }
    QString chatLockedUntilText() const { return m_chatLockedUntilText; }
    QString moderationNoticeText() const { return m_moderationNoticeText; }
    QStringList mutedSenders() const { return m_mutedSenders; }
    QStringList blockedSenders() const { return m_blockedSenders; }
    QString draftText() const { return m_draftText; }
    bool torChatEnabled() const { return m_torChatEnabled; }
    QString channel() const { return m_channel; }
    QString onionHost() const { return m_onionHost; }
    int onionPort() const { return m_onionPort; }
    QString socksHost() const { return m_socksHost; }
    int socksPort() const { return m_socksPort; }

    Q_INVOKABLE void dismissModerationNotice();
    Q_INVOKABLE bool isSenderMuted(const QString &sender) const;
    Q_INVOKABLE bool isSenderBlocked(const QString &sender) const;
    Q_INVOKABLE void muteSender(const QString &sender);
    Q_INVOKABLE void unmuteSender(const QString &sender);
    Q_INVOKABLE void blockSender(const QString &sender);
    Q_INVOKABLE void unblockSender(const QString &sender);
    Q_INVOKABLE void clearMessages();
    // Vault-lock hook (desktop TorChatBridge::clearForLock): disconnect,
    // clear transcript/participants/notice/RAM sender lists, release the
    // moderation engine. The 7-day lock and the persisted draft survive.
    Q_INVOKABLE void clearForLock();
    // Re-read lock file + (if wired) persisted lists/settings/draft.
    // Coordinator/AppController calls this after vault unlock.
    Q_INVOKABLE void refreshPersistedState();
    Q_INVOKABLE void setDraftText(const QString &text);
    Q_INVOKABLE void clearDraft();
    Q_INVOKABLE void setTorChatEnabled(bool enabled);
    // Settings setters validate fail-closed and persist via the settings
    // accessors when wired; relay/channel/socks changes apply on the next
    // connect (socks only before Tor first starts). Invalid values are
    // rejected and the previous value is kept.
    Q_INVOKABLE void setChannel(const QString &channel);
    Q_INVOKABLE void setOnionHost(const QString &host);
    Q_INVOKABLE void setOnionPort(int port);
    Q_INVOKABLE void setSocksHost(const QString &host);
    Q_INVOKABLE void setSocksPort(int port);
    Q_INVOKABLE void resetTorSettings();
    Q_INVOKABLE static bool isValidOnionHost(const QString &host);

    // Persistence wiring (C++ only): TorChat has no vault access of
    // its own (it is constructed before vault unlock and must keep
    // working while the vault is locked). AppController wires these
    // to SettingsRepository getString/setString after unlock and
    // clears them (empty std::function) on lock.
    // Keys are the desktop SettingsRepository keys (tor_chat_enabled,
    // tor_onion_host, tor_onion_port, tor_socks_host, tor_socks_port,
    // tor_chat_muted_senders, tor_chat_blocked_senders) plus
    // tor_chat_channel and draft_tor_chat (desktop draft_<key> scheme).
    // Until wired, lists/draft/settings are session-RAM only. The 7-day
    // lock needs no wiring: like desktop it is a device-level file
    // (<AppDataLocation>/chat_moderation_lock.json, until_ms + category
    // only, never message content) so it survives restart/vault deletion.
    using SettingsGetter = std::function<QString(const QString &key, const QString &fallback)>;
    using SettingsSetter = std::function<bool(const QString &key, const QString &value)>;
    void setSettingsAccessors(SettingsGetter getter, SettingsSetter setter);

    // Test hooks (desktop ChatModerationLockStore equivalents).
    void setLockStorageDirectoryForTesting(const QString &directory);
    void setModerationAssetPathForTesting(const QString &path);

signals:
    void changed();
    void moderationStateChanged();
    void localBlockStateChanged();
    void draftTextChanged();
    void torSettingsChanged();

private:
    struct ModerationOutcome {
        bool checked = false; // false: engine unavailable (fail-closed)
        int action = 0;       // chatguard::Action: 0 Allow, 1 Nudge, 2 Block
        QString reason;
    };

    static QString generateAnonymousNickname();
    static QString sanitizeOutgoingText(const QString &raw);
    static QString fixedChannel(); // default channel, #moodboost-community

    void setState(const QString &state, const QString &detail);
    void ensureTorThreadStarted();
    void scheduleAttempt();
    void attemptConnect();
    void cleanupSocket();
    void sendRawLine(const QString &line);
    void processIrcLine(const QString &line);
    void appendMessage(const QString &kind, const QString &sender, const QString &content);
    void emitSystem(const QString &text);
    void appendHidden(const QString &sender, const QString &placeholder);

    // Moderation / lock / lists / settings internals.
    bool ensureModerationEngine();
    void releaseModerationEngine();
    ModerationOutcome moderateText(const QString &text);
    void setModerationNotice(const QString &text, bool alsoSystemMessage);
    void imposeChatLock(const QString &categoryKey);
    void refreshLockState();
    QString lockFilePath() const;
    void loadPersistedListsAndSettings();
    void saveSenderLists();
    QString settingValue(const QString &key, const QString &fallback) const;
    void storeSetting(const QString &key, const QString &value);
    void removeMessagesFromSender(const QString &sender);
    QString connectedDetail() const;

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

    // Moderation state. Engine is lazy (first Tor use) and released on
    // disconnect/lock; never loaded at construction/app startup.
    std::unique_ptr<moodboost::chatguard::ModerationEngine> m_engine;
    QString m_moderationAssetPath = QStringLiteral(":/moderation/chatguard_stage1.bin");
    bool m_moderationBusy = false;
    QString m_moderationNoticeText;
    bool m_chatLocked = false;
    qint64 m_chatLockedUntilMs = 0;
    QString m_chatLockedCategory;
    QString m_chatLockedUntilText;
    QTimer m_lockTimer;
    QString m_lockDirOverride;
    QStringList m_mutedSenders;
    QStringList m_blockedSenders;
    QString m_draftText;

    // Tor settings. Defaults are exactly the previously hardcoded values
    // (desktop OFTC onion relay + #moodboost-community) so Android and
    // desktop users stay in the same room unless a setting changes them.
    // torChatEnabled defaults true on Android: the existing tap-to-start
    // is the opt-in and TorChatPage has no enable toggle; a persisted
    // desktop tor_chat_enabled=false is still honored once wired/loaded.
    bool m_torChatEnabled = true;
    QString m_channel = QStringLiteral("#moodboost-community");
    QString m_onionHost = QStringLiteral("oftcnet6xg6roj6d7id4y4cu6dchysacqj2ldgea73qzdagufflqxrid.onion");
    int m_onionPort = 6667;
    QString m_socksHost = QStringLiteral("127.0.0.1");
    int m_socksPort = 9050;

    SettingsGetter m_settingsGetter;
    SettingsSetter m_settingsSetter;

    // libtor thread state (tor_main args must outlive the thread)
    std::atomic<bool> m_torThreadRunning{false};
    bool m_torStartTried = false;
    std::vector<std::string> m_torArgsStorage;
    std::thread m_torThread;
};

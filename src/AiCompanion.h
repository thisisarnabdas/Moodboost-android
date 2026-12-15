// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QFile>
#include <QNetworkAccessManager>
#include <QObject>
#include <QThread>
#include <QTimer>
#include <QVariantList>
#include <atomic>

class QNetworkReply;
class AIWorker;

// On-device LLM companion for Android, ported from the desktop
// AIService/ModelManager design (simplified):
//  - llama.cpp (CPU, arm64) inference on a worker QThread
//  - GGUF models downloaded in-app (data/ai_models.json), SHA-256/size
//    verified, stored in AppDataLocation/models
//  - ChatML prompts built by AppController; output safety filtering is
//    done by AppController before anything is shown/stored.
// When no model is downloaded/loaded, AppController falls back to its
// built-in rule-based replies, so the Companion tab always works.
class AiCompanion : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY changed)
    Q_PROPERTY(QString activeProfileId READ activeProfileId NOTIFY changed)
    Q_PROPERTY(bool activeDownloaded READ activeDownloaded NOTIFY changed)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString partialText READ partialText NOTIFY changed)
    Q_PROPERTY(QString statusText READ statusText NOTIFY changed)
    Q_PROPERTY(bool downloading READ downloading NOTIFY changed)
    Q_PROPERTY(double downloadProgress READ downloadProgress NOTIFY changed)
    Q_PROPERTY(qint64 downloadReceived READ downloadReceived NOTIFY changed)
    Q_PROPERTY(qint64 downloadTotal READ downloadTotal NOTIFY changed)

public:
    explicit AiCompanion(QObject *parent = nullptr);
    ~AiCompanion() override;

    QVariantList profiles() const { return m_profiles; }
    QString activeProfileId() const { return m_activeProfileId; }
    bool activeDownloaded() const;
    bool loaded() const { return m_loaded; }
    bool busy() const { return m_busy; }
    QString partialText() const { return m_partialText; }
    QString statusText() const { return m_statusText; }
    bool downloading() const { return m_downloading; }
    double downloadProgress() const { return m_downloadProgress; }
    qint64 downloadReceived() const { return m_downloadReceived; }
    qint64 downloadTotal() const { return m_downloadTotal; }

    // C++ helpers for AppController
    bool isProfileDownloaded(const QString &id) const;
    QString activeModelPath() const;
    bool activeUseNoThink() const;
    bool isReady() const; // active profile downloaded (loads lazily on use)

    Q_INVOKABLE void selectProfile(const QString &id);
    Q_INVOKABLE void downloadProfile(const QString &id);
    Q_INVOKABLE void cancelDownload();
    Q_INVOKABLE void unloadModel();
    Q_INVOKABLE bool generateChat(const QString &chatmlPrompt, int maxTokens);
    Q_INVOKABLE void cancelGeneration();

signals:
    void changed();
    void generationFinished(const QString &text);
    void generationFailed(const QString &error);

private slots:
    void onGenerationTimeout();
    void onWorkerPartial(const QString &text);
    void onWorkerCompleted(const QString &text);
    void onWorkerFailed(const QString &error);
    void onWorkerModelLoaded(bool loaded);

private:
    struct Profile {
        QString id;
        QString name;
        QString filename;
        QString url;
        qint64 sizeBytes = 0;
        int ramMb = 0;
        qint64 minRamMb = 0;
        QString sha256;
        bool useNoThink = false;
        QString description;
    };

    void loadProfiles();
    void refreshProfiles();
    const Profile *findProfile(const QString &id) const;
    QString modelsDir() const;
    QString pathForProfile(const Profile &p) const;
    static QString computeFileSha256(const QString &path);
    void setStatus(const QString &text);
    void onDownloadFinished();
    void startSingleDownload(const Profile *p);
    void startParallelDownload(const Profile *p);
    void onSegmentFinished(QNetworkReply *reply);
    bool assembleSegments(const Profile *p, const QString &partPath);
    void verifyAndInstallPart(const Profile *p, const QString &partPath);
    void closeSegmentFiles(bool deleteObjects);
    QString segmentPathFor(const Profile &p, int idx) const;
    bool hasPartialDownload(const Profile &p) const;
    void updateParallelProgress();

    QVector<Profile> m_profilesAll;
    QVariantList m_profiles;
    QString m_activeProfileId = QStringLiteral("standard"); // SmolLM2-1.7B-Instruct Q4_K_M (same single model as desktop main)

    bool m_loaded = false;
    bool m_busy = false;
    QString m_partialText;
    QString m_statusText = QStringLiteral("No AI model downloaded yet. You can still chat, and the safety replies will work. Download the model whenever you are ready for full AI replies.");
    bool m_downloading = false;
    double m_downloadProgress = -1.0;
    qint64 m_downloadReceived = 0;
    qint64 m_downloadTotal = 0;
    qint64 m_resumeOffset = 0; // bytes already in the .part file before this request

    QNetworkAccessManager m_net;
    QNetworkReply *m_reply = nullptr;
    QFile m_partFile;
    QString m_downloadingId;
    qint64 m_downloadingExpected = 0;

    // Parallel segmented download state (Range requests per segment,
    // segment files next to the model file, assembled on completion).
    bool m_parallel = false;
    bool m_forceSingle = false;
    QVector<QNetworkReply *> m_segReplies;
    QVector<QFile *> m_segFiles;
    QVector<qint64> m_segStart;     // absolute file offset of each segment
    QVector<qint64> m_segReceived;  // bytes incl. resumed, per segment
    QVector<qint64> m_segLength;    // expected length per segment

    bool ramInsufficientForActive() const;
    static qint64 detectTotalRamMb();

    QTimer m_generationTimer; // 180s fail-closed timeout (like desktop)
    QTimer m_inactivityTimer; // unload model after 10 min idle (like desktop)

    std::atomic<bool> m_cancelFlag{false};
    QThread m_thread;
    AIWorker *m_worker = nullptr; // defined in .cpp, lives on m_thread
};

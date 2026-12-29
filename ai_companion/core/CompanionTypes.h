// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "CompanionConfig.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <cstdint>
#include <expected>
#include <limits>
#include <vector>

namespace moodboost::companion {

/// Public status values mirrored by AiCompanion::Status.
enum class CompanionStatus : std::uint8_t {
    NotDownloaded = 0,
    Downloading = 1,
    Verifying = 2,
    Ready = 3,
    Error = 4,
    Paused = 5,
    WaitingForNetwork = 6
};

/// Internal error codes. Never shown directly in QML; AiCompanion maps these to
/// short, generic, model-free messages.
enum class CompanionError : std::uint8_t {
    None = 0,
    Network,
    Storage,
    DiskSpace,
    Integrity,
    Engine,
    Cancelled
};

[[nodiscard]] constexpr const char* errorName(CompanionError error) noexcept
{
    switch (error) {
    case CompanionError::None:
        return "None";
    case CompanionError::Network:
        return "Network";
    case CompanionError::Storage:
        return "Storage";
    case CompanionError::DiskSpace:
        return "DiskSpace";
    case CompanionError::Integrity:
        return "Integrity";
    case CompanionError::Engine:
        return "Engine";
    case CompanionError::Cancelled:
        return "Cancelled";
    }
    return "Unknown";
}

/// One file of the multi-file model manifest. `name` is a plain file name
/// inside the model folder (never a path); the downloader rejects anything
/// else so a manifest can never write outside the staging folder.
struct CompanionManifestFile {
    QString name;
    QUrl url;
    qint64 sizeBytes = 0;
    QString sha256Hex;
};

/// Runtime configuration. The default manifest comes from the private
/// compile-time table in CompanionConfig.h; tests may inject a manifest
/// with local HTTP URLs and a temporary storage directory.
struct CompanionRuntimeOptions {
    std::vector<CompanionManifestFile> manifest;
    QString storageDir;
    // Download reliability tuning (tests shrink these; production defaults
    // come from CompanionConfig.h constants via fromDefaults()).
    int retryBaseDelayMs = config::kRetryBaseDelayMs;
    int retryMaxDelayMs = config::kRetryMaxDelayMs;
    int maxRetryAttempts = config::kMaxRetryAttempts;
    qint64 fsyncIntervalBytes = config::kFsyncIntervalBytes;

    [[nodiscard]] static CompanionRuntimeOptions fromDefaults()
    {
        CompanionRuntimeOptions options;
        options.storageDir = config::storageDirectory();
        const QString baseUrl = QString::fromUtf8(config::kModelBaseUrl.data(),
                                                  static_cast<qsizetype>(config::kModelBaseUrl.size()));
        options.manifest.reserve(config::kModelFiles.size());
        for (const config::ModelFileSpec& spec : config::kModelFiles) {
            CompanionManifestFile file;
            file.name = QString::fromUtf8(spec.name.data(),
                                          static_cast<qsizetype>(spec.name.size()));
            file.url = QUrl(baseUrl + file.name);
            file.sizeBytes = spec.sizeBytes;
            file.sha256Hex = QString::fromLatin1(spec.sha256Hex.data(),
                                                 static_cast<qsizetype>(spec.sha256Hex.size()))
                                 .toLower();
            options.manifest.push_back(std::move(file));
        }
        return options;
    }

    /// Sum of manifest file sizes; 0 when the manifest is empty or would
    /// overflow (both are rejected by isValid()).
    [[nodiscard]] qint64 totalSizeBytes() const noexcept
    {
        qint64 total = 0;
        for (const CompanionManifestFile& file : manifest) {
            if (file.sizeBytes <= 0
                || total > std::numeric_limits<qint64>::max() - file.sizeBytes) {
                return 0;
            }
            total += file.sizeBytes;
        }
        return total;
    }

    /// Installed model folder: storageDir/model. The engine is constructed
    /// with this directory; it holds config.json and friends plus the
    /// installed.json marker.
    [[nodiscard]] QString finalModelDir() const
    {
        return QDir(storageDir).filePath(QStringLiteral("model"));
    }

    /// Download staging folder: storageDir/model.part (sibling of the final
    /// folder, same volume, so publishing is an atomic rename).
    [[nodiscard]] QString stagingModelDir() const
    {
        return QDir(storageDir).filePath(QStringLiteral("model.part"));
    }

    /// Completion marker written last inside staging, before the rename
    /// into place. Carries the manifest hash it was installed from.
    [[nodiscard]] QString installedMarkerPath() const
    {
        return QDir(finalModelDir()).filePath(QStringLiteral("installed.json"));
    }

    [[nodiscard]] QString stagingMarkerPath() const
    {
        return QDir(stagingModelDir()).filePath(QStringLiteral("installed.json"));
    }

    [[nodiscard]] QString modelFilePath(const QString& name) const
    {
        return QDir(finalModelDir()).filePath(name);
    }

    [[nodiscard]] QString stagingFilePath(const QString& name) const
    {
        return QDir(stagingModelDir()).filePath(name);
    }

    [[nodiscard]] QString partFilePath(const QString& name) const
    {
        return QDir(stagingModelDir()).filePath(name + QStringLiteral(".part"));
    }

    [[nodiscard]] QString partMetaFilePath(const QString& name) const
    {
        return QDir(stagingModelDir()).filePath(name + QStringLiteral(".part.meta"));
    }

    /// Obsolete single-file artifact leftovers from before the MNN model
    /// folder. They can never be used again; setup deletes them whenever
    /// found, together with any model folder that does not match the
    /// current manifest.
    [[nodiscard]] QStringList obsoleteArtifactPaths() const
    {
        const QDir dir(storageDir);
        return {dir.filePath(QStringLiteral("companion.bin")),
                dir.filePath(QStringLiteral("companion.bin.part")),
                dir.filePath(QStringLiteral("companion.bin.part.meta"))};
    }

    /// Stable identity of this manifest: SHA-256 over the canonical
    /// name/size/sha256 lines in manifest order. Stored in installed.json
    /// so a model installed from a different manifest is never "Ready".
    [[nodiscard]] QString manifestHashHex() const
    {
        QCryptographicHash hash(QCryptographicHash::Sha256);
        for (const CompanionManifestFile& file : manifest) {
            hash.addData(file.name.toUtf8());
            hash.addData(QByteArrayView("\0", 1));
            hash.addData(QByteArray::number(file.sizeBytes));
            hash.addData(QByteArrayView("\0", 1));
            hash.addData(file.sha256Hex.toLatin1().toLower());
            hash.addData(QByteArrayView("\n", 1));
        }
        return QString::fromLatin1(hash.result().toHex());
    }

    /// The one shared "installed" predicate (chat gate and helpers alike):
    /// the marker exists, names this exact manifest, and every manifest
    /// file is present in the final folder with its exact size. Hashes
    /// were verified at download time; startup checks sizes only, so
    /// launching never hashes ~174 MB.
    [[nodiscard]] bool isInstalled() const
    {
        if (!isValid()) {
            return false;
        }
        QFile marker(installedMarkerPath());
        if (!marker.open(QIODevice::ReadOnly)) {
            return false;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(marker.readAll());
        if (!doc.isObject()
            || doc.object().value(QStringLiteral("manifest_hash")).toString()
                   != manifestHashHex()) {
            return false;
        }
        for (const CompanionManifestFile& file : manifest) {
            const QFileInfo info(modelFilePath(file.name));
            if (!info.exists() || !info.isFile() || info.size() != file.sizeBytes) {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] bool isValid() const
    {
        if (storageDir.isEmpty() || manifest.empty() || totalSizeBytes() <= 0) {
            return false;
        }
        QStringList seenNames;
        for (const CompanionManifestFile& file : manifest) {
            // Plain file name only: no separators, no traversal, never the
            // marker, never a downloader sidecar suffix.
            if (file.name.isEmpty() || file.name == QStringLiteral(".")
                || file.name == QStringLiteral("..")
                || file.name.contains(QLatin1Char('/'))
                || file.name.contains(QLatin1Char('\\'))
                || file.name == QStringLiteral("installed.json")
                || file.name.endsWith(QStringLiteral(".part"))
                || file.name.endsWith(QStringLiteral(".part.meta"))
                || seenNames.contains(file.name)) {
                return false;
            }
            seenNames.push_back(file.name);
            if (!file.url.isValid()
                || (file.url.scheme() != QStringLiteral("https")
                    && file.url.scheme() != QStringLiteral("http"))) {
                return false;
            }
            if (file.sha256Hex.size() != 64) {
                return false;
            }
            for (const QChar ch : file.sha256Hex) {
                const bool hex = (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
                                 || (ch >= QLatin1Char('a') && ch <= QLatin1Char('f'))
                                 || (ch >= QLatin1Char('A') && ch <= QLatin1Char('F'));
                if (!hex) {
                    return false;
                }
            }
        }
        return true;
    }
};

} // namespace moodboost::companion

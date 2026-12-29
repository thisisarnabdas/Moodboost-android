// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QString>

namespace moodboost {

/// Thin installed-state/path provider for the single on-device companion
/// model. Downloading is owned by the companion download gate
/// (CompanionDownloader); there are no model profiles, no second
/// downloader, and no local-file import.
///
/// All layout/manifest knowledge is delegated to the shared companion
/// runtime options (finalModelDir(), stagingModelDir(), isInstalled()):
/// the model is a folder at <storageDir>/model, staged downloads live at
/// <storageDir>/model.part, and "installed" means the installed.json
/// marker names the current manifest and every manifest file is present
/// with its exact size.
class ModelManager : public QObject {
    Q_OBJECT

public:
    /// `appDataDir` is the application data directory; the companion
    /// storage directory is <appDataDir>/companion. An empty value uses
    /// the companion stack's default storage directory.
    explicit ModelManager(const QString& appDataDir = QString(), QObject* parent = nullptr);
    ~ModelManager() override = default;

    /// Companion storage directory that holds the model folder.
    [[nodiscard]] QString storageDirectory() const { return m_storageDir; }
    /// Final model folder passed to the inference engine.
    [[nodiscard]] QString modelDirectory() const;
    /// Staging folder used while a download is in progress.
    [[nodiscard]] QString stagingDirectory() const;

    /// Shared installed predicate from the companion runtime options.
    [[nodiscard]] bool isModelInstalled() const;

    /// Removes the installed model folder and any staging folder.
    /// Callers must unload any engine using the model first.
    bool deleteModel(QString* errorOut = nullptr);

signals:
    void modelDeleted();

private:
    QString m_storageDir;
};

} // namespace moodboost

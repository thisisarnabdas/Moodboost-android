// SPDX-License-Identifier: GPL-3.0-or-later
#include "ai/ModelManager.h"

#include "CompanionTypes.h"

#include <QDir>
#include <QFile>

namespace moodboost {

namespace {

/// Shared companion runtime options (manifest, layout, installed
/// predicate) with the storage directory rooted at this manager's
/// app-data directory. The manifest itself is never duplicated here.
companion::CompanionRuntimeOptions optionsFor(const QString& storageDir)
{
    companion::CompanionRuntimeOptions options = companion::CompanionRuntimeOptions::fromDefaults();
    options.storageDir = storageDir;
    return options;
}

} // namespace

ModelManager::ModelManager(const QString& appDataDir, QObject* parent)
    : QObject(parent)
    , m_storageDir(appDataDir.trimmed().isEmpty()
                       ? companion::config::storageDirectory()
                       : QDir(appDataDir).filePath(QStringLiteral("companion")))
{
    // Obsolete artifacts and any model folder that does not match the
    // current manifest can never be loaded again; remove them whenever
    // found at setup.
    const companion::CompanionRuntimeOptions options = optionsFor(m_storageDir);
    for (const QString& path : options.obsoleteArtifactPaths()) {
        QFile::remove(path);
    }
    if (!options.isInstalled()) {
        QDir(options.finalModelDir()).removeRecursively();
    }
}

QString ModelManager::modelDirectory() const
{
    return optionsFor(m_storageDir).finalModelDir();
}

QString ModelManager::stagingDirectory() const
{
    return optionsFor(m_storageDir).stagingModelDir();
}

bool ModelManager::isModelInstalled() const
{
    return optionsFor(m_storageDir).isInstalled();
}

bool ModelManager::deleteModel(QString* errorOut)
{
    bool ok = true;
    for (const QString& path : {modelDirectory(), stagingDirectory()}) {
        QDir dir(path);
        if (dir.exists() && !dir.removeRecursively()) {
            ok = false;
        }
    }
    if (!ok && errorOut != nullptr) {
        *errorOut = QStringLiteral("Could not remove the local AI model files.");
    }
    if (ok) {
        emit modelDeleted();
    }
    return ok;
}

} // namespace moodboost

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/SecureBuffer.h"
#include "core/Types.h"

#include <QByteArray>
#include <QJsonObject>
#include <QString>

namespace moodboost {

enum class JweStatus {
    Ok,
    InvalidMetadata,
    IncorrectPassphrase,
    IntegrityFailure,
    IoError
};

struct JweDecryptResult {
    JweStatus status = JweStatus::InvalidMetadata;
    QJsonObject payload;
    VaultUiPrefs uiPrefs;
    int pbkdf2Iterations = 0;
    QString errorMessage;

    bool ok() const noexcept { return status == JweStatus::Ok; }
};

/// Single-file Moodboost vault/backup format:
/// flattened JWE JSON Serialization (RFC 7516), password-based
/// PBES2-HS512+A256KW key management (RFC 7518 section 4.8), A256GCM content
/// encryption, fresh random p2s/iv per write, and a zlib-compressed JSON
/// payload. All JOSE operations are performed by cjose.
class JweVault {
public:
    static constexpr int kDefaultIterations = 600000;
    static constexpr int kMinIterations = 300000;
    static constexpr int kMaxIterations = 1000000;

    static constexpr qsizetype kMaxVaultFileBytes = 64LL * 1024LL * 1024LL;
    static constexpr qsizetype kMaxPayloadJsonBytes = 128LL * 1024LL * 1024LL;

    static constexpr const char* kKeyAlgorithm = "PBES2-HS512+A256KW";
    static constexpr const char* kContentEncryption = "A256GCM";

    /// Startup check: verifies the linked cjose/OpenSSL build reports itself.
    static bool verifyBackend(QString* versionOut = nullptr);

    /// Serializes and encrypts `payload` into a compact JWE JSON file body.
    static bool encrypt(const QJsonObject& payload,
                        const SecureByteBuffer& passphrase,
                        const VaultUiPrefs& uiPrefs,
                        int pbkdf2Iterations,
                        QByteArray& outFileBytes,
                        QString* errorOut = nullptr);

    /// Imports and decrypts a JWE JSON vault file using cjose.
    static JweDecryptResult decrypt(const QByteArray& fileBytes,
                                    const SecureByteBuffer& passphrase);

    /// Reads the authenticated protected header's `ui` block without decrypting.
    /// Returns defaults when the file or header cannot be parsed.
    static VaultUiPrefs readUiPrefsFromBytes(const QByteArray& fileBytes);

    static QJsonObject uiPrefsToJson(const VaultUiPrefs& prefs);
    static VaultUiPrefs uiPrefsFromJson(const QJsonObject& obj);

private:
    struct ParsedHeader {
        QJsonObject header;
        VaultUiPrefs uiPrefs;
        int pbkdf2Iterations = 0;
    };

    static bool parseEnvelope(const QByteArray& fileBytes,
                              QJsonObject& topLevelOut,
                              ParsedHeader& headerOut,
                              QString* errorOut);
};

} // namespace moodboost

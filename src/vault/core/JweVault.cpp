// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/JweVault.h"

#include <cjose/cjose.h>
#include <openssl/crypto.h>
#include <openssl/opensslv.h>

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>

namespace moodboost {

namespace {

constexpr qsizetype kMaxUiHeaderBytes = 4096;

struct JwkDeleter {
    void operator()(cjose_jwk_t* jwk) const noexcept {
        if (jwk != nullptr) {
            cjose_jwk_release(jwk);
        }
    }
};

struct JweDeleter {
    void operator()(cjose_jwe_t* jwe) const noexcept {
        if (jwe != nullptr) {
            cjose_jwe_release(jwe);
        }
    }
};

struct HeaderDeleter {
    void operator()(cjose_header_t* header) const noexcept {
        if (header != nullptr) {
            cjose_header_release(header);
        }
    }
};

using JwkPtr = std::unique_ptr<cjose_jwk_t, JwkDeleter>;
using JwePtr = std::unique_ptr<cjose_jwe_t, JweDeleter>;
using HeaderPtr = std::unique_ptr<cjose_header_t, HeaderDeleter>;

QString cjoseErrorText(const cjose_err& err, const QString& fallback)
{
    if (err.message != nullptr && err.message[0] != '\0') {
        return QString::fromUtf8(err.message);
    }
    return fallback;
}

void cleanseByteArray(QByteArray& bytes) noexcept
{
    if (!bytes.isEmpty()) {
        OPENSSL_cleanse(bytes.data(), static_cast<std::size_t>(bytes.size()));
    }
    bytes.clear();
}

/// Builds the password-backed oct JWK cjose expects for PBES2. The JSON and
/// base64url temporaries are scrubbed before returning.
JwkPtr importPasswordJwk(const SecureByteBuffer& passphrase, cjose_err& err)
{
    if (passphrase.empty() || passphrase.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return {};
    }
    QByteArray raw(reinterpret_cast<const char*>(passphrase.data()),
                   static_cast<qsizetype>(passphrase.size()));
    QByteArray encoded = raw.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    cleanseByteArray(raw);
    QByteArray json;
    json.reserve(encoded.size() + 24);
    json.append("{\"kty\":\"oct\",\"k\":\"");
    json.append(encoded);
    json.append("\"}");

    cjose_jwk_t* jwk = cjose_jwk_import(json.constData(), static_cast<size_t>(json.size()), &err);
    cleanseByteArray(encoded);
    cleanseByteArray(json);
    return JwkPtr(jwk);
}

bool decodeBase64UrlStrict(const QString& text, QByteArray& out)
{
    const QByteArray encoded = text.toLatin1();
    if (encoded.isEmpty() || encoded.size() > 4096) {
        return false;
    }
    const auto decoded = QByteArray::fromBase64Encoding(
        encoded, QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded) {
        return false;
    }
    out = *decoded;
    return true;
}

bool validateUiPrefsObject(const QJsonValue& value, VaultUiPrefs& out)
{
    if (value.isUndefined() || value.isNull()) {
        out = {};
        return true;
    }
    if (!value.isObject()) {
        return false;
    }
    const QByteArray compact = QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact);
    if (compact.size() > kMaxUiHeaderBytes) {
        return false;
    }
    out = JweVault::uiPrefsFromJson(value.toObject());
    return true;
}

} // namespace

QJsonObject JweVault::uiPrefsToJson(const VaultUiPrefs& prefs)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("theme"), prefs.theme);
    obj.insert(QStringLiteral("language"), prefs.language);
    obj.insert(QStringLiteral("textScale"), std::clamp(prefs.textScale, 85, 150));
    return obj;
}

VaultUiPrefs JweVault::uiPrefsFromJson(const QJsonObject& obj)
{
    VaultUiPrefs prefs;
    const QString theme = obj.value(QStringLiteral("theme")).toString(QStringLiteral("system")).trimmed().toLower();
    prefs.theme = (theme == QLatin1String("light") || theme == QLatin1String("dark")
                   || theme == QLatin1String("system"))
                      ? theme
                      : QStringLiteral("system");
    const QString language = obj.value(QStringLiteral("language")).toString(QStringLiteral("en")).trimmed().toLower();
    prefs.language = language.isEmpty() ? QStringLiteral("en") : language;
    const int scale = obj.value(QStringLiteral("textScale")).toInt(100);
    prefs.textScale = std::clamp(scale, 85, 150);
    return prefs;
}

bool JweVault::verifyBackend(QString* versionOut)
{
    const char* cjoseVersion = cjose_version();
    const bool ok = cjoseVersion != nullptr && cjoseVersion[0] != '\0';
    if (versionOut != nullptr) {
        *versionOut = QStringLiteral("cjose %1 / %2")
                          .arg(QString::fromLatin1(ok ? cjoseVersion : "unavailable"),
                               QString::fromLatin1(OPENSSL_VERSION_TEXT));
    }
    return ok;
}

bool JweVault::parseEnvelope(const QByteArray& fileBytes,
                             QJsonObject& topLevelOut,
                             ParsedHeader& headerOut,
                             QString* errorOut)
{
    auto fail = [&](const QString& message) {
        if (errorOut != nullptr) {
            *errorOut = message;
        }
        return false;
    };

    if (fileBytes.isEmpty()) {
        return fail(QStringLiteral("Vault file is empty."));
    }
    if (fileBytes.size() > kMaxVaultFileBytes) {
        return fail(QStringLiteral("Vault file is larger than the supported limit."));
    }

    QJsonParseError parseErr{};
    const QJsonDocument doc = QJsonDocument::fromJson(fileBytes, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        return fail(QStringLiteral("Vault file is not a valid JWE JSON document."));
    }
    const QJsonObject root = doc.object();

    // Moodboost writes one flattened recipient. Reject multi-recipient forms
    // and any unprotected header parameters so algorithm/policy fields are
    // always integrity-protected.
    if (root.contains(QStringLiteral("recipients"))) {
        return fail(QStringLiteral("Multi-recipient JWE vaults are not supported."));
    }
    for (const QString& key : {QStringLiteral("protected"), QStringLiteral("iv"),
                               QStringLiteral("ciphertext"), QStringLiteral("tag"),
                               QStringLiteral("encrypted_key")}) {
        if (!root.value(key).isString() || root.value(key).toString().isEmpty()) {
            return fail(QStringLiteral("Vault file is missing required JWE member '%1'.").arg(key));
        }
    }
    for (const QString& key : {QStringLiteral("unprotected"), QStringLiteral("header")}) {
        const QJsonValue v = root.value(key);
        if (!v.isUndefined() && !v.isNull() && (!v.isObject() || !v.toObject().isEmpty())) {
            return fail(QStringLiteral("Unprotected JWE header parameters are not allowed in a Moodboost vault."));
        }
    }

    QByteArray protectedBytes;
    if (!decodeBase64UrlStrict(root.value(QStringLiteral("protected")).toString(), protectedBytes)) {
        return fail(QStringLiteral("Vault protected header is not valid base64url."));
    }
    QJsonParseError headerErr{};
    const QJsonDocument headerDoc = QJsonDocument::fromJson(protectedBytes, &headerErr);
    if (headerErr.error != QJsonParseError::NoError || !headerDoc.isObject()) {
        return fail(QStringLiteral("Vault protected header is not valid JSON."));
    }
    const QJsonObject header = headerDoc.object();

    if (header.value(QStringLiteral("alg")).toString() != QLatin1String(kKeyAlgorithm)) {
        return fail(QStringLiteral("Unsupported vault key-management algorithm."));
    }
    if (header.value(QStringLiteral("enc")).toString() != QLatin1String(kContentEncryption)) {
        return fail(QStringLiteral("Unsupported vault content-encryption algorithm."));
    }
    if (header.contains(QStringLiteral("zip"))) {
        return fail(QStringLiteral("Unsupported JWE compression parameter."));
    }

    const QJsonValue p2cValue = header.value(QStringLiteral("p2c"));
    if (!p2cValue.isDouble()) {
        return fail(QStringLiteral("Vault PBKDF2 iteration count is missing or invalid."));
    }
    const double p2cDouble = p2cValue.toDouble(-1.0);
    if (!std::isfinite(p2cDouble) || std::floor(p2cDouble) != p2cDouble
        || p2cDouble < static_cast<double>(kMinIterations)
        || p2cDouble > static_cast<double>(kMaxIterations)) {
        return fail(QStringLiteral("Vault PBKDF2 iteration count is outside the accepted security range."));
    }
    const int p2c = static_cast<int>(p2cDouble);

    const QJsonValue p2sValue = header.value(QStringLiteral("p2s"));
    if (!p2sValue.isString()) {
        return fail(QStringLiteral("Vault PBES2 salt is missing."));
    }
    QByteArray p2s;
    if (!decodeBase64UrlStrict(p2sValue.toString(), p2s) || p2s.size() < 8 || p2s.size() > 1024) {
        return fail(QStringLiteral("Vault PBES2 salt is invalid."));
    }

    VaultUiPrefs uiPrefs;
    if (!validateUiPrefsObject(header.value(QStringLiteral("ui")), uiPrefs)) {
        return fail(QStringLiteral("Vault UI preferences header is invalid."));
    }

    topLevelOut = root;
    headerOut.header = header;
    headerOut.uiPrefs = uiPrefs;
    headerOut.pbkdf2Iterations = p2c;
    return true;
}

bool JweVault::encrypt(const QJsonObject& payload,
                       const SecureByteBuffer& passphrase,
                       const VaultUiPrefs& uiPrefs,
                       int pbkdf2Iterations,
                       QByteArray& outFileBytes,
                       QString* errorOut)
{
    auto fail = [&](const QString& message) {
        if (errorOut != nullptr) {
            *errorOut = message;
        }
        outFileBytes.clear();
        return false;
    };

    if (pbkdf2Iterations < kMinIterations || pbkdf2Iterations > kMaxIterations) {
        return fail(QStringLiteral("PBKDF2 iteration count is outside the accepted security range."));
    }
    if (passphrase.empty()) {
        return fail(QStringLiteral("Passphrase is empty."));
    }

    QByteArray jsonPayload = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    if (jsonPayload.isEmpty() || jsonPayload.size() > kMaxPayloadJsonBytes) {
        cleanseByteArray(jsonPayload);
        return fail(QStringLiteral("Vault payload is too large."));
    }
    QByteArray compressed = qCompress(jsonPayload, 6);
    cleanseByteArray(jsonPayload);
    if (compressed.isEmpty()) {
        return fail(QStringLiteral("Could not compress the vault payload."));
    }

    cjose_err err{};
    JwkPtr jwk = importPasswordJwk(passphrase, err);
    if (!jwk) {
        cleanseByteArray(compressed);
        return fail(QStringLiteral("Could not prepare the vault encryption key."));
    }

    HeaderPtr header(cjose_header_new(&err));
    if (!header) {
        cleanseByteArray(compressed);
        return fail(QStringLiteral("Could not create the JWE header."));
    }

    const QByteArray p2cText = QByteArray::number(pbkdf2Iterations);
    const QByteArray uiJson = QJsonDocument(uiPrefsToJson(uiPrefs)).toJson(QJsonDocument::Compact);
    const bool headerOk =
        cjose_header_set(header.get(), CJOSE_HDR_ALG, CJOSE_HDR_ALG_PBES2_HS512_A256KW, &err)
        && cjose_header_set(header.get(), CJOSE_HDR_ENC, CJOSE_HDR_ENC_A256GCM, &err)
        && cjose_header_set_raw(header.get(), CJOSE_HDR_P2C, p2cText.constData(), &err)
        && cjose_header_set_raw(header.get(), "ui", uiJson.constData(), &err);
    if (!headerOk) {
        cleanseByteArray(compressed);
        return fail(QStringLiteral("Could not configure the JWE header."));
    }

    JwePtr jwe(cjose_jwe_encrypt(jwk.get(), header.get(),
                                 reinterpret_cast<const uint8_t*>(compressed.constData()),
                                 static_cast<size_t>(compressed.size()), &err));
    cleanseByteArray(compressed);
    if (!jwe) {
        return fail(QStringLiteral("Vault encryption failed: %1")
                        .arg(cjoseErrorText(err, QStringLiteral("cryptographic error"))));
    }

    char* exported = cjose_jwe_export_json(jwe.get(), &err);
    if (exported == nullptr) {
        return fail(QStringLiteral("Vault serialization failed: %1")
                        .arg(cjoseErrorText(err, QStringLiteral("JWE export error"))));
    }
    const QByteArray exportedBytes(exported, static_cast<qsizetype>(std::strlen(exported)));
    cjose_get_dealloc()(exported);

    QJsonParseError parseErr{};
    const QJsonDocument exportedDoc = QJsonDocument::fromJson(exportedBytes, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !exportedDoc.isObject()) {
        return fail(QStringLiteral("cjose returned an invalid JWE JSON serialization."));
    }
    outFileBytes = QJsonDocument(exportedDoc.object()).toJson(QJsonDocument::Compact);
    return true;
}

JweDecryptResult JweVault::decrypt(const QByteArray& fileBytes,
                                   const SecureByteBuffer& passphrase)
{
    JweDecryptResult result;
    QJsonObject topLevel;
    ParsedHeader parsed;
    QString parseError;
    if (!parseEnvelope(fileBytes, topLevel, parsed, &parseError)) {
        result.status = JweStatus::InvalidMetadata;
        result.errorMessage = parseError;
        return result;
    }
    if (passphrase.empty()) {
        result.status = JweStatus::IncorrectPassphrase;
        result.errorMessage = QStringLiteral("Incorrect passphrase");
        return result;
    }

    cjose_err err{};
    JwkPtr jwk = importPasswordJwk(passphrase, err);
    if (!jwk) {
        result.status = JweStatus::IncorrectPassphrase;
        result.errorMessage = QStringLiteral("Incorrect passphrase");
        return result;
    }

    JwePtr jwe(cjose_jwe_import_json(fileBytes.constData(), static_cast<size_t>(fileBytes.size()), &err));
    if (!jwe) {
        result.status = JweStatus::InvalidMetadata;
        result.errorMessage = QStringLiteral("Vault file is not a valid JWE object.");
        return result;
    }

    size_t plainLen = 0;
    uint8_t* plain = cjose_jwe_decrypt(jwe.get(), jwk.get(), &plainLen, &err);
    if (plain == nullptr) {
        if (err.code == CJOSE_ERR_INVALID_ARG) {
            result.status = JweStatus::InvalidMetadata;
            result.errorMessage = QStringLiteral("Vault file failed JWE validation.");
        } else {
            result.status = JweStatus::IncorrectPassphrase;
            result.errorMessage = QStringLiteral("Incorrect passphrase or corrupted vault file.");
        }
        return result;
    }

    QByteArray compressed(reinterpret_cast<const char*>(plain), static_cast<qsizetype>(plainLen));
    OPENSSL_cleanse(plain, plainLen);
    cjose_get_dealloc()(plain);

    if (compressed.size() < 4) {
        cleanseByteArray(compressed);
        result.status = JweStatus::IntegrityFailure;
        result.errorMessage = QStringLiteral("Vault payload is truncated.");
        return result;
    }
    const quint32 expectedSize = qFromBigEndian<quint32>(compressed.constData());
    if (expectedSize == 0 || expectedSize > static_cast<quint32>(kMaxPayloadJsonBytes)) {
        cleanseByteArray(compressed);
        result.status = JweStatus::IntegrityFailure;
        result.errorMessage = QStringLiteral("Vault payload declares an invalid size.");
        return result;
    }
    QByteArray jsonPayload = qUncompress(compressed);
    cleanseByteArray(compressed);
    if (jsonPayload.isEmpty() || jsonPayload.size() != static_cast<qsizetype>(expectedSize)) {
        cleanseByteArray(jsonPayload);
        result.status = JweStatus::IntegrityFailure;
        result.errorMessage = QStringLiteral("Vault payload could not be decompressed.");
        return result;
    }

    QJsonParseError payloadErr{};
    const QJsonDocument payloadDoc = QJsonDocument::fromJson(jsonPayload, &payloadErr);
    cleanseByteArray(jsonPayload);
    if (payloadErr.error != QJsonParseError::NoError || !payloadDoc.isObject()) {
        result.status = JweStatus::IntegrityFailure;
        result.errorMessage = QStringLiteral("Vault payload is not valid JSON.");
        return result;
    }

    result.status = JweStatus::Ok;
    result.payload = payloadDoc.object();
    result.uiPrefs = parsed.uiPrefs;
    result.pbkdf2Iterations = parsed.pbkdf2Iterations;
    return result;
}

VaultUiPrefs JweVault::readUiPrefsFromBytes(const QByteArray& fileBytes)
{
    if (fileBytes.isEmpty() || fileBytes.size() > kMaxVaultFileBytes) {
        return {};
    }
    QJsonParseError parseErr{};
    const QJsonDocument doc = QJsonDocument::fromJson(fileBytes, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        return {};
    }
    const QJsonObject root = doc.object();
    QByteArray protectedBytes;
    if (!decodeBase64UrlStrict(root.value(QStringLiteral("protected")).toString(), protectedBytes)) {
        return {};
    }
    QJsonParseError headerErr{};
    const QJsonDocument headerDoc = QJsonDocument::fromJson(protectedBytes, &headerErr);
    if (headerErr.error != QJsonParseError::NoError || !headerDoc.isObject()) {
        return {};
    }
    VaultUiPrefs prefs;
    if (!validateUiPrefsObject(headerDoc.object().value(QStringLiteral("ui")), prefs)) {
        return {};
    }
    return prefs;
}

} // namespace moodboost

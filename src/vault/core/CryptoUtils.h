// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/SecureBuffer.h"

#include <QString>

#include <cstddef>
#include <cstdint>

namespace moodboost {

/// Small non-cryptographic helper surface around OpenSSL primitives.
/// Vault encryption/key derivation itself lives in cjose (JWE); these helpers
/// cover CSPRNG fills, constant-time comparison, and local passphrase scoring.
class CryptoUtils {
public:
    static constexpr qsizetype kMinPassphraseCharacters = 10;

    /// Fills `buffer` with cryptographically secure random bytes (OpenSSL RAND_bytes).
    static void fillRandomBytes(std::uint8_t* buffer, std::size_t length) noexcept;

    /// Constant-time equality for equal-length buffers via CRYPTO_memcmp.
    static bool constantTimeEquals(const SecureByteBuffer& a, const SecureByteBuffer& b) noexcept;

    /// Counts UTF-8 code points without creating a QString copy of the passphrase.
    static qsizetype utf8CodePointCount(const SecureByteBuffer& utf8) noexcept;

    /// Evaluates passphrase strength locally (0..100 score; requires >= 10 characters).
    static int evaluatePassphraseStrength(const QString& passphrase, QString* feedbackOut = nullptr);
};

} // namespace moodboost

// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/CryptoUtils.h"

#include <openssl/crypto.h>
#include <openssl/rand.h>

#include <algorithm>
#include <limits>

namespace moodboost {

void CryptoUtils::fillRandomBytes(std::uint8_t* buffer, std::size_t length) noexcept {
    if (buffer == nullptr || length == 0) {
        return;
    }
    std::size_t offset = 0;
    while (offset < length) {
        const std::size_t chunk = std::min<std::size_t>(
            length - offset,
            static_cast<std::size_t>(std::numeric_limits<int>::max()));
        if (RAND_bytes(buffer + offset, static_cast<int>(chunk)) != 1) {
            OPENSSL_cleanse(buffer + offset, length - offset);
            return;
        }
        offset += chunk;
    }
}

bool CryptoUtils::constantTimeEquals(const SecureByteBuffer& a, const SecureByteBuffer& b) noexcept {
    if (a.size() != b.size() || a.empty()) {
        return false;
    }
    return CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
}

qsizetype CryptoUtils::utf8CodePointCount(const SecureByteBuffer& utf8) noexcept {
    qsizetype count = 0;
    for (std::uint8_t byte : utf8) {
        // Count every byte that is not a UTF-8 continuation byte (10xxxxxx).
        if ((byte & 0xC0u) != 0x80u) {
            ++count;
        }
    }
    return count;
}

int CryptoUtils::evaluatePassphraseStrength(const QString& passphrase, QString* feedbackOut) {
    const int len = passphrase.size();
    if (len == 0) {
        if (feedbackOut) *feedbackOut = QStringLiteral("Enter a master passphrase (at least 10 characters).");
        return 0;
    }

    bool hasLower = false;
    bool hasUpper = false;
    bool hasDigit = false;
    bool hasSymbol = false;
    for (QChar ch : passphrase) {
        if (ch.isLower()) hasLower = true;
        else if (ch.isUpper()) hasUpper = true;
        else if (ch.isDigit()) hasDigit = true;
        else hasSymbol = true;
    }
    const int classes = (hasLower ? 1 : 0) + (hasUpper ? 1 : 0) + (hasDigit ? 1 : 0) + (hasSymbol ? 1 : 0);

    if (len < 10) {
        if (feedbackOut) *feedbackOut = QStringLiteral("Too short. Minimum 10 characters required.");
        return std::min(35, len * 3);
    }

    int score = 40 + std::min(40, (len - 10) * 4) + classes * 5;
    score = std::clamp(score, 0, 100);

    if (feedbackOut) {
        if (score >= 80) *feedbackOut = QStringLiteral("Strong password.");
        else if (score >= 60) *feedbackOut = QStringLiteral("Good password. Longer phrases make it even stronger.");
        else *feedbackOut = QStringLiteral("Acceptable length. Mix words, numbers, or symbols for extra strength.");
    }
    return score;
}

} // namespace moodboost

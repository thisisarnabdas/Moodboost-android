// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace moodboost::chatguard {

/// Errors returned by binary/file loaders instead of throwing exceptions.
enum class LoadError : std::uint8_t {
    FileOpenFailed = 0,
    InvalidMagic,
    UnsupportedVersion,
    TruncatedFile,
    ChecksumMismatch
};

/// Detected message language; selects per-language thresholds.
enum class Language : std::uint8_t {
    English = 0,
    Bangla = 1,
    Banglish = 2
};

/// Final policy action produced by the moderation engine.
enum class Action : std::uint8_t {
    Allow = 0,
    Nudge = 1,
    Block = 2
};

/// `ModerationResult::stageUsed` values.
inline constexpr std::uint8_t kStageFastRules = 0;
inline constexpr std::uint8_t kStageLinear = 1;

/// Stable explanation strings produced by the engine.
inline constexpr auto kReasonEmpty = "empty";
inline constexpr auto kReasonSpam = "spam";
inline constexpr auto kReasonBlocklist = "blocklist";
inline constexpr auto kReasonStage1 = "stage1";
inline constexpr auto kReasonStage1Evasion = "stage1_evasion";
inline constexpr auto kReasonStage1BanglishFold = "stage1_banglish_fold";
inline constexpr auto kReasonDistressProtection = "distress_protection";
inline constexpr auto kReasonContactLink = "contact_link";
inline constexpr auto kReasonContactPhone = "contact_phone";
inline constexpr auto kReasonContactEmail = "contact_email";

struct ModerationResult {
    Action action = Action::Allow;
    float score = 0.0f;
    std::uint8_t stageUsed = kStageLinear;
    QString reason;
};

[[nodiscard]] constexpr Action actionForScore(float score,
                                              float thresholdNudge,
                                              float thresholdBlock) noexcept
{
    if (score >= thresholdBlock) {
        return Action::Block;
    }
    if (score >= thresholdNudge) {
        return Action::Nudge;
    }
    return Action::Allow;
}

[[nodiscard]] constexpr const char* loadErrorName(LoadError error) noexcept
{
    switch (error) {
    case LoadError::FileOpenFailed:
        return "FileOpenFailed";
    case LoadError::InvalidMagic:
        return "InvalidMagic";
    case LoadError::UnsupportedVersion:
        return "UnsupportedVersion";
    case LoadError::TruncatedFile:
        return "TruncatedFile";
    case LoadError::ChecksumMismatch:
        return "ChecksumMismatch";
    }
    return "Unknown";
}

// FNV-1a 64-bit, used for both feature hashing and the model-file checksum.
inline constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
inline constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

[[nodiscard]] constexpr std::uint64_t fnv1a64Update(std::uint64_t hash,
                                                    std::string_view bytes) noexcept
{
    for (const char ch : bytes) {
        hash ^= static_cast<unsigned char>(ch);
        hash *= kFnvPrime;
    }
    return hash;
}

/// Hash prefix + token (for example "w:" + "hello" or "c:" + " a ").
[[nodiscard]] constexpr std::uint64_t fnv1a64(std::string_view prefix,
                                              std::string_view token) noexcept
{
    return fnv1a64Update(fnv1a64Update(kFnvOffsetBasis, prefix), token);
}

[[nodiscard]] constexpr std::uint64_t fnv1a64Bytes(std::span<const std::byte> bytes) noexcept
{
    std::uint64_t hash = kFnvOffsetBasis;
    for (const std::byte value : bytes) {
        hash ^= std::to_integer<std::uint8_t>(value);
        hash *= kFnvPrime;
    }
    return hash;
}

static_assert(fnv1a64("", "") == 14695981039346656037ULL);
static_assert(fnv1a64("w:", "hello") == 0xb4f3fb0f6425b9f4ULL);
static_assert(fnv1a64("w:", "hello world") == 0xfb9be49ee4aa47e8ULL);
static_assert(fnv1a64("c:", " a ") == 0x5c1404f5c3856fd1ULL);
static_assert(fnv1a64("w:", "<URL>") == 0x1d4f712aaaca3b05ULL);
static_assert(fnv1a64("c:", "\xE0\xA6\xAC\xE0\xA6\xBE\xE0\xA6\x82\xE0\xA6\xB2\xE0\xA6\xBE")
              == 0xf5843e75da9c7a6aULL);

// Constexpr little-endian readers built on std::bit_cast/std::byteswap.

[[nodiscard]] constexpr std::optional<std::uint16_t>
readU16LE(std::span<const std::byte> bytes, std::size_t offset = 0) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 2) {
        return std::nullopt;
    }
    std::array<std::byte, 2> raw{bytes[offset], bytes[offset + 1]};
    std::uint16_t value = std::bit_cast<std::uint16_t>(raw);
    if constexpr (std::endian::native == std::endian::big) {
        value = std::byteswap(value);
    }
    return value;
}

[[nodiscard]] constexpr std::optional<std::uint32_t>
readU32LE(std::span<const std::byte> bytes, std::size_t offset = 0) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 4) {
        return std::nullopt;
    }
    std::array<std::byte, 4> raw{bytes[offset],
                                 bytes[offset + 1],
                                 bytes[offset + 2],
                                 bytes[offset + 3]};
    std::uint32_t value = std::bit_cast<std::uint32_t>(raw);
    if constexpr (std::endian::native == std::endian::big) {
        value = std::byteswap(value);
    }
    return value;
}

[[nodiscard]] constexpr std::optional<std::uint64_t>
readU64LE(std::span<const std::byte> bytes, std::size_t offset = 0) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 8) {
        return std::nullopt;
    }
    std::array<std::byte, 8> raw{bytes[offset],
                                 bytes[offset + 1],
                                 bytes[offset + 2],
                                 bytes[offset + 3],
                                 bytes[offset + 4],
                                 bytes[offset + 5],
                                 bytes[offset + 6],
                                 bytes[offset + 7]};
    std::uint64_t value = std::bit_cast<std::uint64_t>(raw);
    if constexpr (std::endian::native == std::endian::big) {
        value = std::byteswap(value);
    }
    return value;
}

[[nodiscard]] constexpr std::optional<float>
readF32LE(std::span<const std::byte> bytes, std::size_t offset = 0) noexcept
{
    const std::optional<std::uint32_t> bits = readU32LE(bytes, offset);
    if (!bits.has_value()) {
        return std::nullopt;
    }
    return std::bit_cast<float>(*bits);
}

static_assert(readU16LE(std::array{std::byte{0x34}, std::byte{0x12}}) == 0x1234U);
static_assert(readU32LE(std::array{std::byte{0x78},
                                   std::byte{0x56},
                                   std::byte{0x34},
                                   std::byte{0x12}})
              == 0x12345678U);
static_assert(readU64LE(std::array{std::byte{0xEF},
                                   std::byte{0xCD},
                                   std::byte{0xAB},
                                   std::byte{0x89},
                                   std::byte{0x67},
                                   std::byte{0x45},
                                   std::byte{0x23},
                                   std::byte{0x01}})
              == 0x0123456789ABCDEFULL);
static_assert(readF32LE(std::array{std::byte{0x00},
                                   std::byte{0x00},
                                   std::byte{0x80},
                                   std::byte{0x3F}})
              == 1.0F);

} // namespace moodboost::chatguard

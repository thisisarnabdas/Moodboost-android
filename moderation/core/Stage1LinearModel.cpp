// SPDX-License-Identifier: GPL-3.0-or-later
#include "Stage1LinearModel.h"

#include <QByteArray>
#include <QFile>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <ranges>
#include <utility>

namespace moodboost::chatguard {

namespace {

constexpr std::size_t kHeaderReservedOffset = 44;

bool isAsciiWhitespace(char ch) noexcept
{
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f' || ch == '\v';
}

bool isFinite(float value) noexcept
{
    return std::isfinite(static_cast<double>(value));
}

// Encodes one code point as UTF-8 into `out` (at least 4 bytes); returns
// the byte count. Lets the char-ngram hasher stream bytes into FNV-1a
// instead of materializing each window in a scratch string first.
std::size_t encodeUtf8(char32_t cp, char* out) noexcept
{
    if (cp <= 0x7F) {
        out[0] = static_cast<char>(cp);
        return 1;
    }
    if (cp <= 0x7FF) {
        out[0] = static_cast<char>(0xC0 | (cp >> 6));
        out[1] = static_cast<char>(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp <= 0xFFFF) {
        out[0] = static_cast<char>(0xE0 | (cp >> 12));
        out[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out[2] = static_cast<char>(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = static_cast<char>(0xF0 | (cp >> 18));
    out[1] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out[2] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out[3] = static_cast<char>(0x80 | (cp & 0x3F));
    return 4;
}

bool decodeUtf8(std::string_view text, std::vector<char32_t>& out)
{
    out.reserve(out.size() + text.size());
    std::size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<unsigned char>(text[i]);
        char32_t cp = 0;
        std::size_t length = 0;
        if (lead < 0x80) {
            cp = lead;
            length = 1;
        } else if ((lead & 0xE0) == 0xC0) {
            cp = lead & 0x1F;
            length = 2;
        } else if ((lead & 0xF0) == 0xE0) {
            cp = lead & 0x0F;
            length = 3;
        } else if ((lead & 0xF8) == 0xF0) {
            cp = lead & 0x07;
            length = 4;
        } else {
            return false;
        }
        if (i + length > text.size()) {
            return false;
        }
        for (std::size_t k = 1; k < length; ++k) {
            const auto cont = static_cast<unsigned char>(text[i + k]);
            if ((cont & 0xC0) != 0x80) {
                return false;
            }
            cp = (cp << 6) | (cont & 0x3F);
        }
        out.push_back(cp);
        i += length;
    }
    return true;
}

double sigmoid(double value) noexcept
{
    if (value >= 0.0) {
        const double z = std::exp(-value);
        return 1.0 / (1.0 + z);
    }
    const double z = std::exp(value);
    return z / (1.0 + z);
}

template <typename T>
std::optional<T> readValueAt(std::span<const std::byte> data, std::size_t offset);

template <>
std::optional<std::uint16_t> readValueAt<std::uint16_t>(std::span<const std::byte> data,
                                                         std::size_t offset)
{
    return readU16LE(data, offset);
}

template <>
std::optional<std::uint32_t> readValueAt<std::uint32_t>(std::span<const std::byte> data,
                                                         std::size_t offset)
{
    return readU32LE(data, offset);
}

template <>
std::optional<float> readValueAt<float>(std::span<const std::byte> data, std::size_t offset)
{
    return readF32LE(data, offset);
}

} // namespace

std::expected<Stage1LinearModel, LoadError>
Stage1LinearModel::loadFromBytes(std::span<const std::byte> data)
{
    if (data.size() < kHeaderBytes) {
        return std::unexpected(LoadError::TruncatedFile);
    }
    if (data[0] != std::byte{'C'} || data[1] != std::byte{'G'}
        || data[2] != std::byte{'M'} || data[3] != std::byte{'1'}) {
        return std::unexpected(LoadError::InvalidMagic);
    }

    const auto version = readU16LE(data, 4);
    const auto headerBytes = readU16LE(data, 6);
    if (!version.has_value() || !headerBytes.has_value()) {
        return std::unexpected(LoadError::TruncatedFile);
    }
    if (*version != kVersion || *headerBytes != kHeaderBytes) {
        return std::unexpected(LoadError::UnsupportedVersion);
    }

    const auto featureCount = readU32LE(data, 8);
    const auto bias = readF32LE(data, 16);
    const auto thresholdNudge = readF32LE(data, 20);
    const auto thresholdBlock = readF32LE(data, 24);
    const auto stage2Low = readF32LE(data, 28);
    const auto stage2High = readF32LE(data, 32);
    const auto idfScale = readF32LE(data, 36);
    const auto weightScale = readF32LE(data, 40);
    const auto reserved = readU32LE(data, kHeaderReservedOffset);
    if (!featureCount.has_value() || !bias.has_value() || !thresholdNudge.has_value()
        || !thresholdBlock.has_value() || !stage2Low.has_value() || !stage2High.has_value()
        || !idfScale.has_value() || !weightScale.has_value() || !reserved.has_value()) {
        return std::unexpected(LoadError::TruncatedFile);
    }

    Stage1Config config;
    config.featureCount = *featureCount;
    config.charMinN = std::to_integer<std::uint8_t>(data[12]);
    config.charMaxN = std::to_integer<std::uint8_t>(data[13]);
    config.wordMinN = std::to_integer<std::uint8_t>(data[14]);
    config.wordMaxN = std::to_integer<std::uint8_t>(data[15]);
    config.bias = *bias;
    config.thresholdNudge = *thresholdNudge;
    config.thresholdBlock = *thresholdBlock;
    config.stage2Low = *stage2Low;
    config.stage2High = *stage2High;
    config.idfScale = *idfScale;
    config.weightScale = *weightScale;

    if (config.featureCount == 0 || config.featureCount > kMaxFeatureCount
        || *reserved != 0) {
        return std::unexpected(LoadError::UnsupportedVersion);
    }
    if (config.charMinN == 0 || config.charMinN > config.charMaxN || config.charMaxN > 16
        || config.wordMinN == 0 || config.wordMinN > config.wordMaxN || config.wordMaxN > 2) {
        return std::unexpected(LoadError::UnsupportedVersion);
    }
    if (!isFinite(config.bias) || !isFinite(config.thresholdNudge)
        || !isFinite(config.thresholdBlock) || !isFinite(config.stage2Low)
        || !isFinite(config.stage2High) || !isFinite(config.idfScale)
        || !isFinite(config.weightScale)) {
        return std::unexpected(LoadError::UnsupportedVersion);
    }
    if (config.thresholdNudge < 0.0F || config.thresholdNudge > 1.0F
        || config.thresholdBlock < 0.0F || config.thresholdBlock > 1.0F
        || config.thresholdNudge > config.thresholdBlock
        || config.stage2Low < 0.0F || config.stage2High > 1.0F
        || config.stage2Low > config.stage2High
        || config.idfScale <= 0.0F || config.weightScale < 0.0F) {
        return std::unexpected(LoadError::UnsupportedVersion);
    }

    const std::uint64_t payloadBytes = std::uint64_t{config.featureCount} * kFeatureBytes;
    const std::uint64_t expectedBytes = std::uint64_t{kHeaderBytes} + payloadBytes + kChecksumBytes;
    if (expectedBytes > std::numeric_limits<std::size_t>::max()
        || data.size() < expectedBytes) {
        return std::unexpected(LoadError::TruncatedFile);
    }
    if (data.size() != expectedBytes) {
        return std::unexpected(LoadError::ChecksumMismatch);
    }

    const auto computedChecksum = fnv1a64Bytes(data.first(data.size() - kChecksumBytes));
    const auto storedChecksum = readU64LE(data, data.size() - kChecksumBytes);
    if (!storedChecksum.has_value() || *storedChecksum != computedChecksum) {
        return std::unexpected(LoadError::ChecksumMismatch);
    }

    std::vector<Stage1Feature> features;
    features.reserve(config.featureCount);
    std::size_t offset = kHeaderBytes;
    for (std::uint32_t i = 0; i < config.featureCount; ++i) {
        const auto hash = readU64LE(data, offset);
        const auto idf = readF32LE(data, offset + 8);
        const auto weight = readF32LE(data, offset + 12);
        if (!hash.has_value() || !idf.has_value() || !weight.has_value()) {
            return std::unexpected(LoadError::TruncatedFile);
        }
        if (!isFinite(*idf) || !isFinite(*weight) || *idf <= 0.0F) {
            return std::unexpected(LoadError::ChecksumMismatch);
        }
        if (!features.empty() && *hash <= features.back().hash) {
            return std::unexpected(LoadError::ChecksumMismatch);
        }
        features.push_back(Stage1Feature{*hash, *idf, *weight});
        offset += kFeatureBytes;
    }

    Stage1LinearModel model;
    model.m_config = config;
    model.m_features = std::move(features);
    model.m_hashScratch.reserve(128);
    model.m_matchScratch.reserve(128);
    model.m_codepointScratch.reserve(64);
    return model;
}

std::expected<Stage1LinearModel, LoadError>
Stage1LinearModel::loadFromFile(const QString& filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return std::unexpected(LoadError::FileOpenFailed);
    }
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        return std::unexpected(LoadError::FileOpenFailed);
    }
    const auto* raw = reinterpret_cast<const std::byte*>(bytes.constData());
    return loadFromBytes(std::span<const std::byte>(raw, static_cast<std::size_t>(bytes.size())));
}

void Stage1LinearModel::releaseScratch()
{
    std::vector<std::uint64_t>().swap(m_hashScratch);
    std::vector<Match>().swap(m_matchScratch);
    std::vector<char32_t>().swap(m_codepointScratch);
    std::string().swap(m_utf8Scratch);
}

void Stage1LinearModel::appendWordNgrams(std::string_view utf8)
{
    const std::uint8_t minN = m_config.wordMinN;
    const std::uint8_t maxN = m_config.wordMaxN;

    std::size_t previousStart = std::string_view::npos;
    std::size_t previousLength = 0;
    std::size_t position = 0;
    while (position < utf8.size()) {
        while (position < utf8.size() && isAsciiWhitespace(utf8[position])) {
            ++position;
        }
        if (position >= utf8.size()) {
            break;
        }
        const std::size_t start = position;
        while (position < utf8.size() && !isAsciiWhitespace(utf8[position])) {
            ++position;
        }
        const std::string_view current = utf8.substr(start, position - start);

        if (minN <= 1 && maxN >= 1) {
            appendHash(fnv1a64("w:", current));
        }
        if (minN <= 2 && maxN >= 2 && previousStart != std::string_view::npos) {
            // FNV-1a is streaming: hashing "w:" + prev + " " + current in
            // pieces equals hashing the concatenated bigram string.
            std::uint64_t hash = fnv1a64("w:", utf8.substr(previousStart, previousLength));
            hash = fnv1a64Update(hash, " ");
            appendHash(fnv1a64Update(hash, current));
        }
        previousStart = start;
        previousLength = position - start;
    }
}

void Stage1LinearModel::appendCharNgrams(std::string_view utf8)
{
    const std::uint8_t minN = m_config.charMinN;
    const std::uint8_t maxN = m_config.charMaxN;

    std::size_t position = 0;
    while (position < utf8.size()) {
        while (position < utf8.size() && isAsciiWhitespace(utf8[position])) {
            ++position;
        }
        if (position >= utf8.size()) {
            break;
        }
        const std::size_t start = position;
        while (position < utf8.size() && !isAsciiWhitespace(utf8[position])) {
            ++position;
        }
        const std::string_view token = utf8.substr(start, position - start);

        m_codepointScratch.clear();
        m_codepointScratch.push_back(U' ');
        if (!decodeUtf8(token, m_codepointScratch)) {
            // Invalid UTF-8 never reaches here from Qt strings; fall back to bytes-as-codepoints.
            m_codepointScratch.resize(1);
            for (const unsigned char byte : token) {
                m_codepointScratch.push_back(static_cast<char32_t>(byte));
            }
        }
        m_codepointScratch.push_back(U' ');

        const std::size_t paddedLength = m_codepointScratch.size();
        for (std::uint8_t n = minN; n <= maxN; ++n) {
            const std::size_t width = n;
            std::size_t offset = 0;

            auto emitWindow = [&](std::size_t at, std::size_t count) {
                std::uint64_t hash = fnv1a64Update(kFnvOffsetBasis, "c:");
                char bytes[4];
                for (std::size_t k = 0; k < count && (at + k) < paddedLength; ++k) {
                    const std::size_t len = encodeUtf8(m_codepointScratch[at + k], bytes);
                    hash = fnv1a64Update(hash, std::string_view(bytes, len));
                }
                appendHash(hash);
            };

            emitWindow(0, width);
            while (offset + width < paddedLength) {
                ++offset;
                emitWindow(offset, width);
            }
            if (offset == 0) {
                // Matches sklearn's _char_wb_ngrams: short words emit the padded
                // word once at the smallest n-gram length and stop.
                break;
            }
        }
    }
}

float Stage1LinearModel::predictProbability(const QString& normalizedText)
{
    // Reused scratch instead of a fresh QByteArray per scored view (up to
    // four views per message). Encoding matches QString::toUtf8() exactly,
    // including dropping unpaired surrogates (verified against Qt 6.12;
    // QStringEncoder would emit U+FFFD instead, changing feature hashes).
    m_utf8Scratch.clear();
    m_utf8Scratch.reserve(static_cast<std::size_t>(normalizedText.size()) * 3);
    for (qsizetype i = 0; i < normalizedText.size(); ++i) {
        const ushort u = normalizedText.at(i).unicode();
        char bytes[4];
        std::size_t len = 0;
        if (QChar::isHighSurrogate(u)) {
            if (i + 1 < normalizedText.size()
                && QChar::isLowSurrogate(normalizedText.at(i + 1).unicode())) {
                len = encodeUtf8(QChar::surrogateToUcs4(
                                     u, normalizedText.at(i + 1).unicode()),
                                 bytes);
                ++i;
            }
        } else if (!QChar::isLowSurrogate(u)) {
            len = encodeUtf8(static_cast<char32_t>(u), bytes);
        }
        m_utf8Scratch.append(bytes, len);
    }
    const std::string_view utf8(m_utf8Scratch);

    m_hashScratch.clear();
    m_matchScratch.clear();
    appendWordNgrams(utf8);
    appendCharNgrams(utf8);

    if (!m_hashScratch.empty()) {
        std::ranges::sort(m_hashScratch);
    }

    double normSquared = 0.0;
    std::size_t i = 0;
    while (i < m_hashScratch.size()) {
        std::size_t j = i + 1;
        while (j < m_hashScratch.size() && m_hashScratch[j] == m_hashScratch[i]) {
            ++j;
        }
        const std::uint64_t hash = m_hashScratch[i];
        const auto it = std::ranges::lower_bound(m_features.begin(), m_features.end(), hash,
                                                 {}, &Stage1Feature::hash);
        if (it != m_features.end() && it->hash == hash) {
            const double tf = 1.0 + std::log(static_cast<double>(j - i));
            const double value = tf * static_cast<double>(it->idf)
                                 * static_cast<double>(m_config.idfScale);
            m_matchScratch.push_back(Match{value,
                                           it->weight * m_config.weightScale});
            normSquared += value * value;
        }
        i = j;
    }

    double logit = static_cast<double>(m_config.bias);
    if (normSquared > 0.0) {
        const double inverseNorm = 1.0 / std::sqrt(normSquared);
        for (const Match& match : m_matchScratch) {
            logit += static_cast<double>(match.weight) * match.tfidf * inverseNorm;
        }
    }
    return static_cast<float>(sigmoid(logit));
}

} // namespace moodboost::chatguard

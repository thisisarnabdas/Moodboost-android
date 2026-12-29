// SPDX-License-Identifier: GPL-3.0-or-later
#include "ai/EnglishGate.h"

#include <QByteArray>
#include <QFile>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace moodboost {

namespace {

// ---------------------------------------------------------------------------
// L1: script gate + tokenization
// ---------------------------------------------------------------------------

// Diacritic-folded loanwords accepted despite non-ASCII Latin letters.
// Keep in sync with LOANWORDS in tools/english_gate_data/vocab.py.
const QSet<QString>& loanwords()
{
    static const QSet<QString> words = {
        QStringLiteral("cafe"), QStringLiteral("resume"),
        QStringLiteral("naive"), QStringLiteral("facade"),
        QStringLiteral("fiance"), QStringLiteral("fiancee"),
        QStringLiteral("cliche"), QStringLiteral("pinata"),
        QStringLiteral("jalapeno"), QStringLiteral("creme"),
        QStringLiteral("brulee"), QStringLiteral("souffle"),
        QStringLiteral("touche"), QStringLiteral("protege"),
        QStringLiteral("expose"), QStringLiteral("communique"),
        QStringLiteral("detente"), QStringLiteral("voila"),
        QStringLiteral("deja"), QStringLiteral("pate"),
        QStringLiteral("risque"), QStringLiteral("divorcee"),
        QStringLiteral("nee"), QStringLiteral("tete"),
    };
    return words;
}

struct Token {
    QString text; // lowercase, diacritic-folded, internal apostrophe kept
    bool diacritic = false;
    bool digitTainted = false; // letters glued to digits (abc123): excluded
};

bool isLatinLetter(char32_t cp)
{
    return (cp >= 0x00C0 && cp <= 0x024F) // Latin-1 supplement + Extended-A/B
           || (cp >= 0x1E00 && cp <= 0x1EFF); // Latin Extended Additional
}

// Fold one Latin letter to its ASCII base ("é" -> "e", "ñ" -> "n").
// Returns an empty string when there is no ASCII decomposition.
QString foldLatinLetter(char32_t cp)
{
    const QString decomposed =
        QString::fromUcs4(&cp, 1).normalized(QString::NormalizationForm_D);
    QString folded;
    for (const QChar c : decomposed) {
        if (c.category() == QChar::Mark_NonSpacing) {
            continue;
        }
        if (c.unicode() > 0x7F) {
            return {};
        }
        folded += c.toLower();
    }
    return folded;
}

bool isSkippedChunk(const QString& chunk)
{
    // URLs, e-mail addresses and @mentions carry no language signal.
    return chunk.contains(QStringLiteral("://"))
           || chunk.startsWith(QStringLiteral("www."), Qt::CaseInsensitive)
           || chunk.contains(QLatin1Char('@'));
}

// Extract gate tokens. Returns std::nullopt when L1 rejects (non-Latin
// script, or a diacritic word that is not an allowlisted loanword).
std::optional<std::vector<Token>> tokenize(const QString& text)
{
    std::vector<Token> tokens;
    QStringList chunks;
    QString chunk;
    for (const QChar c : text) {
        if (c.isSpace()) {
            if (!chunk.isEmpty()) {
                chunks.append(chunk);
                chunk.clear();
            }
        } else {
            chunk += c;
        }
    }
    if (!chunk.isEmpty()) {
        chunks.append(chunk);
    }
    for (const QString& chunk : chunks) {
        if (isSkippedChunk(chunk)) {
            continue;
        }
        const std::u32string codepoints = chunk.toStdU32String();
        Token current;
        bool digitAdjacent = false;
        const auto flush = [&]() {
            if (!current.text.isEmpty()) {
                tokens.push_back(std::move(current));
            }
            current = Token{};
            digitAdjacent = false;
        };
        for (std::size_t i = 0; i < codepoints.size(); ++i) {
            const char32_t cp = codepoints[i];
            if ((cp >= U'a' && cp <= U'z') || (cp >= U'A' && cp <= U'Z')) {
                current.text += QChar(static_cast<char16_t>(cp)).toLower();
                current.digitTainted = current.digitTainted || digitAdjacent;
                digitAdjacent = false;
            } else if (isLatinLetter(cp)) {
                const QString folded = foldLatinLetter(cp);
                if (folded.isEmpty()) {
                    return std::nullopt;
                }
                current.text += folded;
                current.diacritic = true;
                current.digitTainted = current.digitTainted || digitAdjacent;
                digitAdjacent = false;
            } else if (QChar::category(cp) == QChar::Mark_NonSpacing) {
                // Combining diacritic on the previous letter.
                if (!current.text.isEmpty()) {
                    current.diacritic = true;
                }
            } else if (const QChar::Category category = QChar::category(cp);
                       category == QChar::Letter_Uppercase
                       || category == QChar::Letter_Lowercase
                       || category == QChar::Letter_Titlecase
                       || category == QChar::Letter_Modifier
                       || category == QChar::Letter_Other) {
                return std::nullopt; // non-Latin script letter
            } else if ((cp == U'\'' || cp == 0x2019) && !current.text.isEmpty()
                       && i + 1 < codepoints.size()
                       && ((codepoints[i + 1] >= U'a' && codepoints[i + 1] <= U'z')
                           || (codepoints[i + 1] >= U'A'
                               && codepoints[i + 1] <= U'Z'))) {
                current.text += QLatin1Char('\'');
                digitAdjacent = false;
            } else if (cp >= U'0' && cp <= U'9') {
                digitAdjacent = true;
                if (!current.text.isEmpty()) {
                    current.digitTainted = true;
                }
            } else {
                flush();
            }
        }
        flush();
    }

    std::vector<Token> kept;
    kept.reserve(tokens.size());
    for (Token& token : tokens) {
        if (token.digitTainted) {
            continue;
        }
        if (token.diacritic && !loanwords().contains(token.text)) {
            return std::nullopt;
        }
        kept.push_back(std::move(token));
    }
    return kept;
}

// ---------------------------------------------------------------------------
// L2: dictionary
// ---------------------------------------------------------------------------

const QSet<QString>& dictionary()
{
    static const QSet<QString> words = [] {
        QSet<QString> loaded;
        QFile file(QStringLiteral(":/ai_helpers/english_dictionary.txt"));
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            while (!file.atEnd()) {
                const QString line =
                    QString::fromUtf8(file.readLine()).trimmed();
                if (!line.isEmpty() && !line.startsWith(QLatin1Char('#'))) {
                    loaded.insert(line);
                }
            }
        }
        return loaded;
    }();
    return words;
}

// Collapse letter runs of 3+ to `keep` copies ("soooo" -> "so"/"soo").
QString collapseElongation(const QString& token, qsizetype keep)
{
    QString out;
    out.reserve(token.size());
    for (qsizetype i = 0; i < token.size();) {
        qsizetype j = i + 1;
        while (j < token.size() && token[j] == token[i]) {
            ++j;
        }
        const qsizetype run = j - i;
        out.append(QString(run >= 3 ? keep : run, token[i]));
        i = j;
    }
    return out;
}

bool stemInDictionary(const QString& token, const QSet<QString>& dict)
{
    if (dict.contains(token)) {
        return true;
    }
    QString t = token;
    t.remove(QLatin1Char('\''));
    if (t != token && dict.contains(t)) {
        return true;
    }
    if (token.endsWith(QStringLiteral("'s"))
        && dict.contains(token.chopped(2))) {
        return true;
    }
    const auto has = [&dict](const QString& candidate) {
        return dict.contains(candidate);
    };
    if (t.endsWith(QStringLiteral("ies")) && t.size() > 4
        && has(t.chopped(3) + QLatin1Char('y'))) {
        return true;
    }
    if (t.endsWith(QStringLiteral("es")) && t.size() > 3 && has(t.chopped(2))) {
        return true;
    }
    if (t.endsWith(QLatin1Char('s')) && t.size() > 2
        && !t.endsWith(QStringLiteral("ss")) && has(t.chopped(1))) {
        return true;
    }
    for (const QString& suffix :
         {QStringLiteral("ing"), QStringLiteral("ed")}) {
        if (t.endsWith(suffix) && t.size() > suffix.size() + 2) {
            const QString base = t.chopped(suffix.size());
            if (has(base) || has(base + QLatin1Char('e'))) {
                return true;
            }
            if (base.size() > 2 && base.back() == base.at(base.size() - 2)
                && has(base.chopped(1))) {
                return true; // doubled consonant: "stopped" -> "stop"
            }
        }
    }
    if (t.endsWith(QLatin1Char('d')) && t.size() > 3 && has(t.chopped(1))) {
        return true;
    }
    return false;
}

bool inDictionary(const QString& token, const QSet<QString>& dict)
{
    return stemInDictionary(token, dict)
           || stemInDictionary(collapseElongation(token, 1), dict)
           || stemInDictionary(collapseElongation(token, 2), dict);
}

// ---------------------------------------------------------------------------
// L3: CGM1 model (vendored minimal loader/inference)
//
// The binary format and feature hashing are identical to ChatGuard's
// Stage1LinearModel (moderation/core/Stage1LinearModel.cpp): CGM1 magic,
// 48-byte header, sorted {u64 hash, f32 idf, f32 weight} features,
// FNV-1a checksum, word 1-2 + char_wb 3-6 TF-IDF (sublinear tf, L2 norm)
// and a logistic sigmoid. The loader is vendored here instead of linking
// chatguard_moderation: tools/check_architecture.py puts both modules in
// layer 3 so the link would be legal, but it would pull the whole
// moderation library and its 1.28 MB Stage 1 resource into every
// mb_ai_helpers consumer (including tst_ai). Header threshold fields:
// thresholdNudge = p_en threshold, stage2Low = unknown-tokens p_en
// threshold, stage2High = en_ratio threshold (thresholdBlock unused).
// ---------------------------------------------------------------------------

constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

std::uint64_t fnv1a64Update(std::uint64_t hash, std::string_view bytes)
{
    for (const char ch : bytes) {
        hash ^= static_cast<unsigned char>(ch);
        hash *= kFnvPrime;
    }
    return hash;
}

std::uint64_t fnv1a64(std::string_view prefix, std::string_view token)
{
    return fnv1a64Update(fnv1a64Update(kFnvOffsetBasis, prefix), token);
}

struct GateFeature {
    std::uint64_t hash = 0;
    float idf = 1.0F;
    float weight = 0.0F;
};

struct GateModel {
    float bias = 0.0F;
    float pEnThreshold = 0.55F;
    float unknownPEnThreshold = 0.45F;
    float enRatioThreshold = 0.60F;
    std::uint8_t charMinN = 3;
    std::uint8_t charMaxN = 6;
    std::vector<GateFeature> features; // sorted by hash

    [[nodiscard]] bool valid() const { return !features.empty(); }
};

template <typename T>
std::optional<T> readLE(const QByteArray& data, std::size_t offset)
{
    if (offset + sizeof(T) > static_cast<std::size_t>(data.size())) {
        return std::nullopt;
    }
    T value{};
    std::memcpy(&value, data.constData() + offset, sizeof(T));
    // CGM1 is little-endian; Moodboost targets are little-endian.
    return value;
}

GateModel loadGateModel()
{
    GateModel model;
    QFile file(QStringLiteral(":/ai_helpers/english_gate.bin"));
    if (!file.open(QIODevice::ReadOnly)) {
        return model;
    }
    const QByteArray data = file.readAll();
    constexpr std::size_t kHeaderBytes = 48;
    constexpr std::size_t kFeatureBytes = 16;
    constexpr std::size_t kChecksumBytes = 8;
    if (data.size() < static_cast<qsizetype>(kHeaderBytes + kChecksumBytes)
        || !data.startsWith(QByteArrayLiteral("CGM1"))) {
        return model;
    }
    const auto version = readLE<std::uint16_t>(data, 4);
    const auto headerBytes = readLE<std::uint16_t>(data, 6);
    const auto featureCount = readLE<std::uint32_t>(data, 8);
    if (!version || *version != 1 || !headerBytes || *headerBytes != kHeaderBytes
        || !featureCount || *featureCount == 0 || *featureCount > 100000) {
        return model;
    }
    const std::size_t expected = kHeaderBytes
                                 + static_cast<std::size_t>(*featureCount)
                                       * kFeatureBytes
                                 + kChecksumBytes;
    if (static_cast<std::size_t>(data.size()) != expected) {
        return model;
    }
    std::uint64_t checksum = kFnvOffsetBasis;
    for (qsizetype i = 0; i < data.size() - static_cast<qsizetype>(kChecksumBytes);
         ++i) {
        checksum ^= static_cast<unsigned char>(data.at(i));
        checksum *= kFnvPrime;
    }
    const auto stored =
        readLE<std::uint64_t>(data, data.size() - kChecksumBytes);
    if (!stored || *stored != checksum) {
        return model;
    }
    const auto bias = readLE<float>(data, 16);
    const auto pEn = readLE<float>(data, 20);
    const auto unknownPEn = readLE<float>(data, 28);
    const auto enRatio = readLE<float>(data, 32);
    if (!bias || !pEn || !unknownPEn || !enRatio
        || !std::isfinite(*bias) || !std::isfinite(*pEn)
        || !std::isfinite(*unknownPEn) || !std::isfinite(*enRatio)) {
        return model;
    }
    model.bias = *bias;
    model.pEnThreshold = *pEn;
    model.unknownPEnThreshold = *unknownPEn;
    model.enRatioThreshold = *enRatio;
    model.charMinN = static_cast<std::uint8_t>(data.at(12));
    model.charMaxN = static_cast<std::uint8_t>(data.at(13));
    if (model.charMinN == 0 || model.charMinN > model.charMaxN
        || model.charMaxN > 16) {
        return GateModel{};
    }
    model.features.reserve(*featureCount);
    std::size_t offset = kHeaderBytes;
    for (std::uint32_t i = 0; i < *featureCount; ++i) {
        const auto hash = readLE<std::uint64_t>(data, offset);
        const auto idf = readLE<float>(data, offset + 8);
        const auto weight = readLE<float>(data, offset + 12);
        if (!hash || !idf || !weight || !std::isfinite(*idf)
            || !std::isfinite(*weight) || *idf <= 0.0F
            || (!model.features.empty()
                && *hash <= model.features.back().hash)) {
            return GateModel{};
        }
        model.features.push_back(GateFeature{*hash, *idf, *weight});
        offset += kFeatureBytes;
    }
    return model;
}

const GateModel& gateModel()
{
    static const GateModel model = loadGateModel();
    return model;
}

// p_en for ASCII lowercase tokens (apostrophes already removed).
double predictPEn(const GateModel& model,
                  const std::vector<std::string>& tokens)
{
    std::vector<std::uint64_t> hashes;
    hashes.reserve(tokens.size() * 24);
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        hashes.push_back(fnv1a64("w:", tokens[i]));
        if (i + 1 < tokens.size()) {
            std::uint64_t hash = fnv1a64("w:", tokens[i]);
            hash = fnv1a64Update(hash, " ");
            hashes.push_back(fnv1a64Update(hash, tokens[i + 1]));
        }
        const std::string padded = " " + tokens[i] + " ";
        for (std::uint8_t n = model.charMinN; n <= model.charMaxN; ++n) {
            std::size_t offset = 0;
            hashes.push_back(fnv1a64(
                "c:", std::string_view(padded).substr(offset, n)));
            while (offset + n < padded.size()) {
                ++offset;
                hashes.push_back(fnv1a64(
                    "c:", std::string_view(padded).substr(offset, n)));
            }
            if (offset == 0) {
                break; // short word: counted once (sklearn char_wb)
            }
        }
    }
    std::ranges::sort(hashes);

    double normSquared = 0.0;
    std::vector<std::pair<double, float>> matches;
    for (std::size_t i = 0; i < hashes.size();) {
        std::size_t j = i + 1;
        while (j < hashes.size() && hashes[j] == hashes[i]) {
            ++j;
        }
        const auto it = std::ranges::lower_bound(
            model.features.begin(), model.features.end(), hashes[i], {},
            &GateFeature::hash);
        if (it != model.features.end() && it->hash == hashes[i]) {
            const double tf = 1.0 + std::log(static_cast<double>(j - i));
            const double value = tf * static_cast<double>(it->idf);
            matches.emplace_back(value, it->weight);
            normSquared += value * value;
        }
        i = j;
    }
    double logit = static_cast<double>(model.bias);
    if (normSquared > 0.0) {
        const double inverseNorm = 1.0 / std::sqrt(normSquared);
        for (const auto& [value, weight] : matches) {
            logit += static_cast<double>(weight) * value * inverseNorm;
        }
    }
    if (logit >= 0.0) {
        return 1.0 / (1.0 + std::exp(-logit));
    }
    const double z = std::exp(logit);
    return z / (1.0 + z);
}

std::string modelToken(const QString& token)
{
    QString stripped = token;
    stripped.remove(QLatin1Char('\''));
    return stripped.toStdString();
}

} // namespace

bool EnglishGate::isEnglish(const QString& text)
{
    const auto tokens = tokenize(text);
    if (!tokens.has_value()) {
        return false; // L1 script/diacritic gate
    }
    if (tokens->empty()) {
        return true; // emoji/numbers/URLs only: reply in English
    }

    const QSet<QString>& dict = dictionary();
    if (dict.isEmpty()) {
        return false; // fail closed: asset missing (broken build)
    }
    std::vector<std::string> unknown;
    std::vector<std::string> all;
    all.reserve(tokens->size());
    for (const Token& token : *tokens) {
        all.push_back(modelToken(token.text));
        if (!inDictionary(token.text, dict)) {
            unknown.push_back(all.back());
        }
    }

    if (tokens->size() <= 2) {
        return unknown.empty(); // 100% dictionary match
    }

    const GateModel& model = gateModel();
    if (!model.valid()) {
        return false; // fail closed: asset missing (broken build)
    }
    const double enRatio =
        1.0 - static_cast<double>(unknown.size())
                  / static_cast<double>(tokens->size());
    if (enRatio < static_cast<double>(model.enRatioThreshold)) {
        return false;
    }
    if (predictPEn(model, all) < static_cast<double>(model.pEnThreshold)) {
        return false;
    }
    if (unknown.size() >= 2
        && predictPEn(model, unknown)
               < static_cast<double>(model.unknownPEnThreshold)) {
        return false;
    }
    return true;
}

QString EnglishGate::englishOnlyNotice()
{
    return QStringLiteral(
        "I can only chat in English right now. Please write in English.");
}

} // namespace moodboost

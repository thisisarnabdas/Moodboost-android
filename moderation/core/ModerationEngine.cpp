// SPDX-License-Identifier: GPL-3.0-or-later
#include "ModerationEngine.h"

#include "ContactInfoGuard.h"
#include "Normalizer.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace moodboost::chatguard {

namespace {

// Keep in sync with BANGLISH_MARKERS in python/policy.py.
constexpr std::array<std::string_view, 202> kBanglishMarkers{
        "ache", "achha", "achi", "acho", "age", "aj", "amader", "amar", "ami", "amra", "apa", "arre", "asa", "asbe", "asbo", "ascche", "asccho", "baire", "bari", "basa", "bazar", "bhabchi", "bhai", "bhalo", "bhitore", "bikel", "bina", "boka", "bola", "bolche", "bolchi", "bolcho", "bolechi", "bolo", "bondhu", "chai", "chaiche", "chaicho", "chaoa", "charai", "chele", "chilo", "chobi", "cholo", "chup", "dada", "dekha", "dekhche", "dekhchi", "dekhcho", "dekho", "deoa", "dhonnobad", "dhur", "din", "diye", "diyecha", "diyechi", "dost", "dupur", "eder", "ei", "ekhane", "ekhon", "ekta", "ektu", "esheche", "eshecho", "eso", "felbo", "gan", "gari", "ghum", "giyeche", "giyecho", "hobe", "hocche", "hoccho", "holo", "hoyeche", "hoyechi", "hoyecho", "issh", "jabe", "jabo", "jacche", "jacchi", "jaccho", "jao", "jawa", "jonno", "joss", "kache", "kaj", "kake", "kar", "kemon", "keno", "khabo", "khacchi", "khaiche", "khaicho", "khao", "kharap", "khawa", "khela", "khub", "khun", "ki", "kino", "kinun", "kire", "kivabe", "kokhon", "kokhono", "kora", "korbe", "korbo", "korchi", "kore", "koreche", "korechi", "korecho", "koris", "koro", "korun", "kosto", "kotha", "kothao", "kothay", "lagche", "lagcho", "lekho", "majhe", "mama", "manush", "mere", "meye", "moddhe", "mon", "morte", "moto", "moton", "na", "nei", "neoa", "niche", "niye", "niyechi", "oder", "oi", "okhane", "onek", "ore", "pacchi", "parche", "parchi", "parcho", "pashe", "pathao", "pawa", "pichone", "plz", "porchi", "pore", "porjonto", "poro", "rasta", "rat", "re", "rekhechi", "samne", "sathe", "sekhane", "shei", "shob", "shona", "shono", "shunche", "shunchi", "shuncho", "sobai", "sokal", "sotti", "sundor", "taka", "thaka", "thakbe", "theke", "to", "toder", "toke", "tomader", "tomake", "tomar", "tor", "tui", "tumi", "uff", "upore", "valo", "yaar"};

// Keep in sync with DISTRESS_MARKERS in python/policy.py. A match
// downgrades Block to Nudge (never Allow, never lock): the message is
// still stopped, the sender is routed to support instead of punishment.
constexpr std::array<std::u16string_view, 65> kDistressMarkers{
        u"i feel so sad",
        u"i feel hopeless",
        u"i feel alone",
        u"i feel empty",
        u"i feel worthless",
        u"i am falling apart",
        u"i am panicking",
        u"i cannot stop crying",
        u"crying all",
        u"nobody would miss me",
        u"wish i could disappear",
        u"burden to everyone",
        u"scared of my own thoughts",
        u"help me calm down",
        u"need someone to talk to",
        u"please stay with me",
        u"do not see a way out",
        u"getting out of bed feels impossible",
        u"i want to die",
        u"i wish i was dead",
        u"kill myself",
        u"end my life",
        u"ami venge porchi",
        u"ami kadchi",
        u"kosto pacchi",
        u"mon khub kharap",
        u"mon valo nai",
        u"keu pase nai",
        u"panic hocche",
        u"hariye jai",
        u"bojhha hoye gechi",
        u"bojha hoye gechi",
        u"morte chai",
        u"bachte chai",
        u"amake shanto hote help",
        u"ekakitto",
        u"faka lagche",
        u"i feel",
        u"feeling sad",
        u"so sad",
        u"very sad",
        u"feel alone",
        u"feel hopeless",
        u"ami khub kosto",
        u"mon kharap",
        u"khub kosto",
        u"আমি খুব কষ্ট",
        u"মন খারাপ",
        u"খুব কষ্ট",
        u"কাঁদছি",
        u"kadchi",
        u"আমি ভেঙে পড়ছি",
        u"আমি কাঁদছি",
        u"কষ্ট পাচ্ছি",
        u"মন খুব খারাপ",
        u"মন ভালো নেই",
        u"কেউ পাশে নেই",
        u"প্যানিক হচ্ছে",
        u"হারিয়ে যাই",
        u"বোঝা হয়ে গেছি",
        u"মরতে চাই",
        u"বাঁচতে চাই",
        u"শান্ত হতে সাহায্য",
        u"একাকীত্ব",
        u"ফাঁকা লাগছে"};

} // namespace

ModerationEngine::ModerationEngine(Stage1LinearModel stage1, FastRules rules)
    : m_stage1(std::move(stage1))
    , m_rules(std::move(rules))
{
}

std::expected<ModerationEngine, LoadError>
ModerationEngine::loadFromBytes(std::span<const std::byte> stage1Bytes,
                                ModerationEngineOptions options)
{
    auto stage1 = Stage1LinearModel::loadFromBytes(stage1Bytes);
    if (!stage1.has_value()) {
        return std::unexpected(stage1.error());
    }
    QString blocklistPath = options.blocklistPath;
    if (blocklistPath.isEmpty() && options.useDefaultBlocklist) {
        blocklistPath = FastRules::defaultBlocklistPath();
    }
    FastRules rules(blocklistPath);
    return ModerationEngine(std::move(*stage1), std::move(rules));
}

std::expected<ModerationEngine, LoadError>
ModerationEngine::loadFromFile(const QString& stage1FilePath, ModerationEngineOptions options)
{
    auto stage1 = Stage1LinearModel::loadFromFile(stage1FilePath);
    if (!stage1.has_value()) {
        return std::unexpected(stage1.error());
    }
    QString blocklistPath = options.blocklistPath;
    if (blocklistPath.isEmpty() && options.useDefaultBlocklist) {
        blocklistPath = FastRules::defaultBlocklistPath();
    }
    FastRules rules(blocklistPath);
    return ModerationEngine(std::move(*stage1), std::move(rules));
}

Language ModerationEngine::detectLanguage(const QString& normalized)
{
    qsizetype bengali = 0;
    qsizetype latinTokens = 0;
    qsizetype banglishHits = 0;
    QString token;
    const auto flushToken = [&] {
        if (token.isEmpty()) {
            return;
        }
        ++latinTokens;
        const std::string utf8 = token.toStdString();
        bool hit = false;
        for (const std::string_view marker : kBanglishMarkers) {
            if (utf8 == marker) {
                hit = true;
                break;
            }
        }
        if (!hit && utf8.size() >= 5) {
            for (const std::string_view suffix : {"cho", "che", "chi", "lam", "len"}) {
                if (utf8.ends_with(suffix)) {
                    hit = true;
                    break;
                }
            }
        }
        if (hit) {
            ++banglishHits;
        }
        token.clear();
    };
    for (const QChar ch : normalized) {
        const char32_t cp = ch.unicode();
        if (cp >= 0x0980 && cp <= 0x09FF) {
            ++bengali;
            flushToken();
        } else if (cp >= 'a' && cp <= 'z') {
            token.append(ch);
        } else {
            flushToken();
        }
    }
    flushToken();
    if (bengali > 0 && bengali >= std::max<qsizetype>(1, latinTokens)) {
        return Language::Bangla;
    }
    if (latinTokens > 0
        && banglishHits >= std::max<qsizetype>(1, latinTokens / 3)) {
        return Language::Banglish;
    }
    if (bengali > 0) {
        return Language::Bangla;
    }
    return Language::English;
}

bool ModerationEngine::isDistress(const QString& normalized)
{
    const QString padded = QStringLiteral(" ") + normalized.toLower() + QStringLiteral(" ");
    for (const std::u16string_view marker : kDistressMarkers) {
        if (padded.contains(QString::fromUtf16(marker.data(),
                                                static_cast<qsizetype>(marker.size())))) {
            return true;
        }
    }
    return false;
}

ModerationResult ModerationEngine::moderate(const QString& rawText)
{
    // Contact info (links/phones/e-mail) is blocked before any scoring;
    // TorChatBridge turns this into a notice with no chat-lock penalty.
    if (const auto contact = ContactInfoGuard::evaluate(rawText); contact.has_value()) {
        return *contact;
    }

    const QString normalized = Normalizer::normalize(rawText);

    if (const auto fast = m_rules.evaluate(normalized); fast.has_value()) {
        return *fast;
    }

    const Stage1Config& cfg = m_stage1.config();
    const Language language = detectLanguage(normalized);
    const LanguageThresholds thresholds = cfg.thresholdsFor(language);
    float score = m_stage1.predictProbability(normalized);
    const char* reason = kReasonStage1;

    // Anti-evasion views (leetspeak, spaced/punctuated letters, homoglyphs):
    // scored only for gray-zone messages or when evasion markers are
    // present, so clean messages on low-end devices cost exactly one pass.
    if (score < thresholds.block
        && (score >= cfg.grayZoneLow || Normalizer::hasEvasionMarkers(normalized))) {
        for (const QString& view : Normalizer::evasionViews(normalized)) {
            const float viewScore = m_stage1.predictProbability(view);
            if (viewScore > score) {
                score = viewScore;
                reason = kReasonStage1Evasion;
            }
        }
    }

    // Banglish folding view (spelling variants: bokaa/buka -> boka):
    // scored only for gray-zone messages or when fold markers are present.
    if (score < thresholds.block
        && (score >= cfg.grayZoneLow || Normalizer::hasBanglishFoldMarkers(normalized))) {
        const QString folded = Normalizer::banglishFoldView(normalized);
        if (folded != normalized) {
            const float viewScore = m_stage1.predictProbability(folded);
            if (viewScore > score) {
                score = viewScore;
                reason = kReasonStage1BanglishFold;
            }
        }
    }

    Action action = actionForScore(score, thresholds.nudge, thresholds.block);
    // Distress protection: first-person distress never locks. Block is
    // downgraded to Nudge (message still stopped, support routing).
    if (action == Action::Block && isDistress(normalized)) {
        action = Action::Nudge;
        reason = kReasonDistressProtection;
    }
    return ModerationResult{action, score, kStageLinear, QString::fromLatin1(reason)};
}

} // namespace moodboost::chatguard

// SPDX-License-Identifier: GPL-3.0-or-later
#include "Normalizer.h"

#include <QRegularExpression>
#include <QString>

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace moodboost::chatguard {

namespace {

using CodePoints = std::vector<char32_t>;

// Keep in sync with python/normalize.py.
constexpr bool isStrippedControl(char32_t cp) noexcept
{
    switch (cp) {
    case 0x00AD: // soft hyphen
    case 0x061C: // Arabic letter mark
    case 0x200B: // zero width space
    case 0x200E: // left-to-right mark
    case 0x200F: // right-to-left mark
    case 0x202A: // LRE
    case 0x202B: // RLE
    case 0x202C: // PDF
    case 0x202D: // LRO
    case 0x202E: // RLO
    case 0x2066: // LRI
    case 0x2067: // RLI
    case 0x2068: // FSI
    case 0x2069: // PDI
    case 0xFEFF: // BOM / zero width no-break space
        return true;
    default:
        return false;
    }
}

constexpr bool isZwjOrZwnj(char32_t cp) noexcept
{
    return cp == 0x200C || cp == 0x200D;
}

constexpr char32_t kBengaliVirama = 0x09CD;

// Whitespace as defined by Python's str.isspace()/str.split().
constexpr bool isPythonWhitespace(char32_t cp) noexcept
{
    return (cp >= 0x09 && cp <= 0x0D) || (cp >= 0x1C && cp <= 0x1F) || cp == 0x20
           || cp == 0x85 || cp == 0xA0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A)
           || cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x205F || cp == 0x3000;
}

// Decodes UTF-16 to code points without the QList<uint> intermediate that
// QString::toUcs4() allocates. Unpaired surrogates become U+FFFD, exactly
// as toUcs4() does (verified against Qt 6.12).
template <typename Fn>
void forEachCodePoint(const QString& text, Fn&& fn)
{
    for (qsizetype i = 0; i < text.size(); ++i) {
        const ushort u = text.at(i).unicode();
        if (QChar::isHighSurrogate(u)) {
            if (i + 1 < text.size() && QChar::isLowSurrogate(text.at(i + 1).unicode())) {
                fn(QChar::surrogateToUcs4(u, text.at(i + 1).unicode()));
                ++i;
            } else {
                fn(char32_t{0xFFFD});
            }
        } else if (QChar::isLowSurrogate(u)) {
            fn(char32_t{0xFFFD});
        } else {
            fn(static_cast<char32_t>(u));
        }
    }
}

CodePoints toCodePoints(const QString& text)
{
    CodePoints out;
    out.reserve(static_cast<std::size_t>(text.size()));
    forEachCodePoint(text, [&out](char32_t cp) { out.push_back(cp); });
    return out;
}

bool isAllAscii(const QString& text) noexcept
{
    for (const QChar ch : text) {
        if (ch.unicode() >= 0x80) {
            return false;
        }
    }
    return true;
}

void appendCodePoint(QString& out, char32_t cp)
{
    if (cp <= 0xFFFF) {
        out.append(QChar(static_cast<ushort>(cp)));
    } else {
        out.append(QChar::highSurrogate(cp));
        out.append(QChar::lowSurrogate(cp));
    }
}

QString fromCodePoints(const CodePoints& cps)
{
    if (cps.empty()) {
        return {};
    }
    return QString::fromUcs4(cps.data(), static_cast<qsizetype>(cps.size()));
}

// Steps 6-8, shared by the ASCII fast path and the full Unicode path.
// `text` must already be lowercased with Bengali digits folded.
QString finishNormalize(QString text)
{
    // 6. Placeholders. URLs first so e-mail/handle/phone patterns cannot cut
    //    pieces out of them. Patterns are duplicated in python/normalize.py.
    //    Each regex is gated on a literal marker it cannot match without, so
    //    clean messages skip four PCRE scans; gates are re-checked on the
    //    current text, so results are identical to running every replace.
    static const QRegularExpression urlRe(QStringLiteral(R"((?:https?://|www\.)\S+)"));
    static const QRegularExpression emailRe(
        QStringLiteral(R"([a-z0-9._%+\-]+@[a-z0-9.\-]+\.[a-z]{2,})"));
    static const QRegularExpression handleRe(QStringLiteral(R"((?<![a-z0-9_])@[a-z0-9_]+)"));
    static const QRegularExpression phoneRe(QStringLiteral(R"((?<!\d)\+?\d{8,}(?!\d))"));

    if (text.contains(QLatin1String("http")) || text.contains(QLatin1String("www."))) {
        text.replace(urlRe, QStringLiteral(" <URL> "));
    }
    if (text.contains(QLatin1Char('@'))) {
        text.replace(emailRe, QStringLiteral(" <EMAIL> "));
        text.replace(handleRe, QStringLiteral(" <USER> "));
    }
    // phoneRe's \d is ASCII-only (no UseUnicodePropertiesOption), so an
    // 8+ run of ASCII digits is a necessary condition for a match.
    qsizetype digitRun = 0;
    bool mayHavePhone = false;
    for (const QChar ch : text) {
        digitRun = (ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) ? digitRun + 1 : 0;
        if (digitRun >= 8) {
            mayHavePhone = true;
            break;
        }
    }
    if (mayHavePhone) {
        text.replace(phoneRe, QStringLiteral(" <PHONE> "));
    }

    // 7+8. Collapse runs of 3+ identical code points to 2, then collapse
    // whitespace to single ASCII spaces and trim. One fused pass feeding
    // deduped code points into the whitespace logic; identical composition.
    QString cleaned;
    cleaned.reserve(text.size());
    bool pendingSpace = false;
    char32_t previous = 0;
    bool hasPrevious = false;
    int runLength = 0;
    forEachCodePoint(text, [&](char32_t cp) {
        if (hasPrevious && cp == previous) {
            ++runLength;
        } else {
            previous = cp;
            hasPrevious = true;
            runLength = 1;
        }
        if (runLength > 2) {
            return;
        }
        if (isPythonWhitespace(cp)) {
            pendingSpace = !cleaned.isEmpty();
            return;
        }
        if (pendingSpace) {
            cleaned.append(QLatin1Char(' '));
            pendingSpace = false;
        }
        appendCodePoint(cleaned, cp);
    });
    return cleaned;
}

QString normalizeImpl(const QString& input)
{
    // ASCII fast path (English/Banglish clean chat): NFKC is the identity on
    // ASCII, and steps 2-4 (stripped controls, joiners, Bengali digits) can
    // never fire, so only lowercasing + steps 6-8 remain.
    if (isAllAscii(input)) {
        return finishNormalize(input.toLower());
    }

    // 1. Unicode NFKC.
    CodePoints current = toCodePoints(input.normalized(QString::NormalizationForm_KC));

    // 2. Strip zero-width characters, soft hyphen, BOM and directional marks
    //    (in-place compaction; write index never passes read index).
    std::size_t write = 0;
    for (std::size_t read = 0; read < current.size(); ++read) {
        if (!isStrippedControl(current[read])) {
            current[write++] = current[read];
        }
    }
    current.resize(write);

    // 3. Strip ZWJ/ZWNJ unless directly adjacent to the Bengali
    //    virama/hasant (adjacency judged in the step-2 output), and
    // 4. fold Bengali digits U+09E6..U+09EF to ASCII 0..9, in one pass.
    write = 0;
    char32_t previousOriginal = 0;
    for (std::size_t read = 0; read < current.size(); ++read) {
        char32_t cp = current[read];
        const char32_t original = cp;
        bool keep = true;
        if (isZwjOrZwnj(cp)) {
            const bool prevVirama = read > 0 && previousOriginal == kBengaliVirama;
            const bool nextVirama =
                read + 1 < current.size() && current[read + 1] == kBengaliVirama;
            keep = prevVirama || nextVirama;
        }
        previousOriginal = original;
        if (!keep) {
            continue;
        }
        if (cp >= 0x09E6 && cp <= 0x09EF) {
            cp = 0x30 + (cp - 0x09E6);
        }
        current[write++] = cp;
    }
    current.resize(write);

    // 5. Lowercase (mirrors Python str.lower() for the supported scripts).
    return finishNormalize(fromCodePoints(current).toLower());
}

} // namespace

QString Normalizer::normalize(const QString& input)
{
    if (input.isEmpty()) {
        return {};
    }
    return normalizeImpl(input);
}

// --- Anti-evasion views ---------------------------------------------------
// Mirrored by evasion_views() in python/normalize.py. Keep in lockstep;
// tests/adversarial_cases.json locks the shared behavior down.

namespace {

bool isLowerLatin(QChar ch) noexcept
{
    const ushort u = ch.unicode();
    return u >= 'a' && u <= 'z';
}

bool isDigit(QChar ch) noexcept
{
    const ushort u = ch.unicode();
    return u >= '0' && u <= '9';
}

bool isLowerAlnum(QChar ch) noexcept
{
    return isLowerLatin(ch) || isDigit(ch);
}

QChar leetFold(QChar ch) noexcept
{
    switch (ch.unicode()) {
    case '0': return QLatin1Char('o');
    case '1': return QLatin1Char('i');
    case '3': return QLatin1Char('e');
    case '4': return QLatin1Char('a');
    case '5': return QLatin1Char('s');
    case '7': return QLatin1Char('t');
    case '@': return QLatin1Char('a');
    case '$': return QLatin1Char('s');
    default: return ch;
    }
}

bool isLeetChar(QChar ch) noexcept
{
    return leetFold(ch) != ch;
}

QChar homoglyphFold(QChar ch) noexcept
{
    switch (ch.unicode()) {
    case 0x0430: return QLatin1Char('a'); // Cyrillic a
    case 0x0435: return QLatin1Char('e'); // Cyrillic e
    case 0x043E: return QLatin1Char('o'); // Cyrillic o
    case 0x0440: return QLatin1Char('p'); // Cyrillic r
    case 0x0441: return QLatin1Char('c'); // Cyrillic s
    case 0x0443: return QLatin1Char('y'); // Cyrillic u
    case 0x0445: return QLatin1Char('x'); // Cyrillic kha
    case 0x0456: return QLatin1Char('i'); // Cyrillic yi
    case 0x0455: return QLatin1Char('s'); // Cyrillic dze
    case 0x04BB: return QLatin1Char('h'); // Cyrillic shha
    case 0x03BF: return QLatin1Char('o'); // Greek omicron
    case 0x03B1: return QLatin1Char('a'); // Greek alpha
    case 0x03B9: return QLatin1Char('i'); // Greek iota
    case 0x03BA: return QLatin1Char('k'); // Greek kappa
    case 0x03BD: return QLatin1Char('v'); // Greek nu
    case 0x03C1: return QLatin1Char('p'); // Greek rho
    case 0x03C4: return QLatin1Char('t'); // Greek tau
    case 0x03C7: return QLatin1Char('x'); // Greek chi
    default: return ch;
    }
}

// Iterates the tokens of QString::split(' ') (KeepEmptyParts) as views,
// without allocating a QStringList of token copies.
template <typename Fn>
void forEachSpaceToken(const QString& text, Fn&& fn)
{
    qsizetype start = 0;
    while (true) {
        const qsizetype space = text.indexOf(QLatin1Char(' '), start);
        if (space < 0) {
            fn(QStringView(text).mid(start));
            return;
        }
        fn(QStringView(text).mid(start, space - start));
        start = space + 1;
    }
}

// Fold leetspeak only inside tokens that contain a Latin letter, so
// prices, years, and "hello!" are untouched.
QString leetView(const QString& normalized)
{
    QString out;
    out.reserve(normalized.size());
    bool first = true;
    forEachSpaceToken(normalized, [&](QStringView token) {
        if (!first) {
            out.push_back(QLatin1Char(' '));
        }
        first = false;
        bool hasLetter = false;
        for (const QChar ch : token) {
            if (isLowerLatin(ch)) {
                hasLetter = true;
                break;
            }
        }
        if (!hasLetter) {
            out += token;
            return;
        }
        for (qsizetype i = 0; i < token.size(); ++i) {
            QChar ch = token.at(i);
            // '!' is leet for 'i' only between letters/digits: id!ot.
            if (ch == QLatin1Char('!') && i > 0 && i + 1 < token.size()
                && isLowerAlnum(token.at(i - 1)) && isLowerAlnum(token.at(i + 1))) {
                ch = QLatin1Char('i');
            } else {
                ch = leetFold(ch);
            }
            out.push_back(ch);
        }
    });
    return out;
}

QString homoglyphView(const QString& normalized)
{
    QString out;
    out.reserve(normalized.size());
    for (const QChar ch : normalized) {
        out.push_back(homoglyphFold(ch));
    }
    return out;
}

// Join spaced/punctuated single characters: "i d i o t" -> "idiot".
// Pure number sequences (counting) are left alone.
QString despaceView(const QString& normalized)
{
    static const QRegularExpression spacedRe(
        QStringLiteral(R"((?<![a-z0-9])(?:[a-z0-9][ .\-_]){2,}[a-z0-9](?![a-z0-9]))"));
    QString out;
    out.reserve(normalized.size());
    qsizetype lastEnd = 0;
    QRegularExpressionMatchIterator it = spacedRe.globalMatch(normalized);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        out += normalized.mid(lastEnd, match.capturedStart() - lastEnd);
        const QString raw = match.captured();
        bool hasLetter = false;
        for (const QChar ch : raw) {
            if (isLowerLatin(ch)) {
                hasLetter = true;
                break;
            }
        }
        if (hasLetter) {
            for (const QChar ch : raw) {
                if (isLowerAlnum(ch)) {
                    out.push_back(ch);
                }
            }
        } else {
            out += raw;
        }
        lastEnd = match.capturedEnd();
    }
    out += normalized.mid(lastEnd);
    return out;
}

// Strip intra-word punctuation: "i.d.i.o.t" -> "idiot", "e-mail" -> "email".
QString depunctView(const QString& normalized)
{
    static const QRegularExpression intraPunctRe(
        QStringLiteral(R"((?<=[a-z])[.\-_/*](?=[a-z]))"));
    QString out = normalized;
    out.replace(intraPunctRe, QString());
    return out;
}

} // namespace

QStringList Normalizer::evasionViews(const QString& normalized)
{
    QStringList views;
    const auto add = [&views, &normalized](const QString& view) {
        if (!view.isEmpty() && view != normalized && !views.contains(view)) {
            views.push_back(view);
        }
    };
    add(leetView(normalized));
    add(homoglyphView(normalized));
    add(despaceView(normalized));
    add(depunctView(normalized));
    // Combined view for stacked evasions such as "1 d 1 0 t".
    QString combined = leetView(homoglyphView(normalized));
    combined = leetView(despaceView(combined));
    combined = depunctView(combined);
    add(combined);
    return views;
}

bool Normalizer::hasEvasionMarkers(const QString& normalized)
{
    // Single pass, no allocation: leet char or '!' touching a letter,
    // a homoglyph, intra-word punctuation, or >=3 single-char tokens.
    int singleCharRun = 0;
    qsizetype tokenLength = 0;
    bool tokenHasLetter = false;
    bool tokenHasLeet = false;
    const auto flushToken = [&]() {
        if (tokenHasLetter && tokenHasLeet) {
            return true;
        }
        singleCharRun = (tokenLength == 1) ? singleCharRun + 1 : 0;
        tokenLength = 0;
        tokenHasLetter = false;
        tokenHasLeet = false;
        return singleCharRun >= 3;
    };
    for (qsizetype i = 0; i < normalized.size(); ++i) {
        const QChar ch = normalized.at(i);
        if (homoglyphFold(ch) != ch) {
            return true;
        }
        if (ch == QLatin1Char(' ')) {
            if (flushToken()) {
                return true;
            }
            continue;
        }
        ++tokenLength;
        if (isLowerLatin(ch)) {
            tokenHasLetter = true;
        }
        if (isLeetChar(ch)) {
            tokenHasLeet = true;
        }
        if (ch == QLatin1Char('!') && i > 0 && i + 1 < normalized.size()
            && isLowerAlnum(normalized.at(i - 1)) && isLowerAlnum(normalized.at(i + 1))) {
            return true;
        }
        if ((ch == QLatin1Char('.') || ch == QLatin1Char('-') || ch == QLatin1Char('_')
             || ch == QLatin1Char('/') || ch == QLatin1Char('*'))
            && i > 0 && i + 1 < normalized.size() && isLowerLatin(normalized.at(i - 1))
            && isLowerLatin(normalized.at(i + 1))) {
            return true;
        }
    }
    return flushToken();
}

// --- Banglish folding view ------------------------------------------------
// Mirrored by fold_banglish()/has_banglish_fold_markers() in
// python/normalize.py. Keep tables and rules in lockstep.

namespace {

// Banglish variant dictionary: exact variant -> canonical spelling.
// Generated from the prototype table; keep in lockstep with
// _BANGLISH_VARIANTS in python/normalize.py.
constexpr std::array<std::pair<std::string_view, std::string_view>, 176> kBanglishVariants{{
    {"achho", "acho"},
    {"acho o", "acho"},
    {"achoo", "acho"},
    {"akhoni", "ekhoni"},
    {"akta", "ekta"},
    {"amar i", "amar"},
    {"ami i", "ami"},
    {"amii", "ami"},
    {"amr", "amar"},
    {"atmahatya a", "atmahatya"},
    {"atmahatyaa", "atmahatya"},
    {"atmohotya", "atmahatya"},
    {"attohotta", "atmahatya"},
    {"baaje", "baje"},
    {"bachte", "bante"},
    {"baje e", "baje"},
    {"bante e", "bante"},
    {"bhaloi", "bhalo"},
    {"bhaloo", "bhalo"},
    {"binamulle e", "binamulle"},
    {"binamulye", "binamulle"},
    {"boka a", "boka"},
    {"bokaa", "boka"},
    {"bokka", "boka"},
    {"bose e", "bose"},
    {"boshe", "bose"},
    {"buka", "boka"},
    {"chaai", "chai"},
    {"chai i", "chai"},
    {"chhobi", "chobi"},
    {"chhuri", "churi"},
    {"chobi i", "chobi"},
    {"chobii", "chobi"},
    {"chup p", "chup"},
    {"chupkor", "chup kor"},
    {"chupp", "chup"},
    {"churi i", "churi"},
    {"click k", "click"},
    {"dhore e", "dhore"},
    {"druto o", "druto"},
    {"ekhn", "ekhon"},
    {"ekhoni i", "ekhoni"},
    {"ekta a", "ekta"},
    {"ektaa", "ekta"},
    {"faltu u", "faltu"},
    {"faltuu", "faltu"},
    {"felbo o", "felbo"},
    {"felboo", "felbo"},
    {"free e", "free"},
    {"fri", "free"},
    {"gaali", "gali"},
    {"gadha a", "gadha"},
    {"gadhaa", "gadha"},
    {"gali i", "gali"},
    {"ghore e", "ghore"},
    {"goru u", "goru"},
    {"harami i", "harami"},
    {"haramii", "harami"},
    {"hatt", "hat"},
    {"hocche e", "hocche"},
    {"hoche", "hocche"},
    {"hochhe", "hocche"},
    {"iccha", "icche"},
    {"icche e", "icche"},
    {"icchee", "icche"},
    {"jaghanno", "joghonno"},
    {"jalai i", "jalai"},
    {"jalaiye", "jalai"},
    {"jaldi i", "jaldi"},
    {"janowar", "janowar"},
    {"januar", "janowar"},
    {"joghonno", "joghonno"},
    {"joldi", "jaldi"},
    {"jouno", "youno"},
    {"kaadbe", "kadbe"},
    {"kadbe e", "kadbe"},
    {"kaman n", "kaman"},
    {"kamano", "kaman"},
    {"katbo o", "katbo"},
    {"katboo", "katbo"},
    {"kemne", "kemon"},
    {"kemonn", "kemon"},
    {"kharap p", "kharap"},
    {"kharapp", "kharap"},
    {"khola mela", "kholamela"},
    {"kholamela a", "kholamela"},
    {"khun n", "khun"},
    {"khunn", "khun"},
    {"kibhabe", "kivabe"},
    {"kibhabeh", "kivabe"},
    {"kine e", "kine"},
    {"kino o", "kino"},
    {"kinun n", "kinun"},
    {"kivabe e", "kivabe"},
    {"kivabee", "kivabe"},
    {"kivabeh", "kivabe"},
    {"klik", "click"},
    {"kor", "kor"},
    {"koree", "kore"},
    {"koro o", "koro"},
    {"koroo", "koro"},
    {"korte e", "korte"},
    {"kukur r", "kukur"},
    {"kutta", "kutta"},
    {"kutta a", "kutta"},
    {"lagche e", "lagche"},
    {"lagchhe", "lagche"},
    {"link k", "link"},
    {"linq", "link"},
    {"marbo o", "marbo"},
    {"marboo", "marbo"},
    {"mere e", "mere"},
    {"merefelbo", "mere felbo"},
    {"more e", "more"},
    {"moree", "more"},
    {"morte e", "morte"},
    {"mortee", "morte"},
    {"mritter r", "mritter"},
    {"mrittur", "mritter"},
    {"mullohin", "mullohin"},
    {"mullohin n", "mullohin"},
    {"mulohin", "mullohin"},
    {"murkha", "murkho"},
    {"murkho o", "murkho"},
    {"murkhoo", "murkho"},
    {"nangto o", "nangto"},
    {"nangtoo", "nangto"},
    {"nengto", "nangto"},
    {"nijeke e", "nijeke"},
    {"nijer r", "nijer"},
    {"nongra a", "nongra"},
    {"nongraa", "nongra"},
    {"nungra", "nongra"},
    {"okejo", "okhejo"},
    {"okhejo o", "okhejo"},
    {"pagla", "pagol"},
    {"pagol l", "pagol"},
    {"pagoll", "pagol"},
    {"patao", "pathao"},
    {"pathaao", "pathao"},
    {"pathao o", "pathao"},
    {"pitaabo", "pitabo"},
    {"pitabo", "pitabo"},
    {"poddhati", "poddhoti"},
    {"poddhoti i", "poddhoti"},
    {"ses", "sesh"},
    {"sesh sh", "sesh"},
    {"shaitan", "shoytan"},
    {"shesh", "sesh"},
    {"shohoje", "sohoje"},
    {"shono o", "shono"},
    {"shotti", "sotti"},
    {"shoytan", "shoytan"},
    {"shuno", "shono"},
    {"sohoje e", "sohoje"},
    {"sono", "shono"},
    {"sotti i", "sotti"},
    {"sotyi", "sotti"},
    {"soytan", "shoytan"},
    {"taka a", "taka"},
    {"takaa", "taka"},
    {"tke", "toke"},
    {"tmi", "tumi"},
    {"tmke", "tomake"},
    {"tmr", "tomar"},
    {"tokei", "toke"},
    {"tomakei", "tomake"},
    {"torr", "tor"},
    {"tuii", "tui"},
    {"tumee", "tumi"},
    {"tumi i", "tumi"},
    {"tumii", "tumi"},
    {"upai", "upay"},
    {"upay y", "upay"},
    {"valo", "bhalo"},
    {"youno o", "youno"},
}};

// English words that must never be folded.
constexpr std::array<std::string_view, 151> kEnglishExceptions{{
    "age", "ago", "agree", "already", "also", "always",
    "amazing", "away", "because", "bee", "been", "before",
    "better", "between", "book", "brother", "cash", "chance",
    "change", "chat", "check", "cheese", "chicken", "child",
    "children", "choose", "church", "cool", "crazy", "day",
    "deep", "degree", "dinner", "door", "ear", "eat",
    "either", "english", "eye", "father", "feed", "feel",
    "finish", "fish", "floor", "follow", "food", "free",
    "good", "green", "happy", "he", "hello", "help",
    "here", "home", "hope", "house", "how", "job",
    "keep", "lazy", "letter", "little", "look", "may",
    "meet", "moon", "mother", "need", "neither", "noon",
    "other", "phone", "photo", "photos", "phrase", "physical",
    "play", "please", "pool", "poor", "pretty", "push",
    "really", "room", "say", "school", "sea", "see",
    "seed", "seem", "shall", "share", "she", "ship",
    "shop", "short", "should", "show", "shut", "size",
    "sleep", "soon", "sorry", "stay", "street", "summer",
    "tea", "than", "thanks", "that", "the", "them",
    "then", "these", "they", "thing", "think", "this",
    "those", "three", "through", "today", "together", "tomorrow",
    "tool", "tree", "wash", "way", "weather", "week",
    "what", "when", "where", "whether", "which", "who",
    "why", "winter", "wish", "with", "without", "yellow",
    "yes", "you", "your", "yours", "zero", "zone",
    "zoo",
}};

bool isLatinToken(std::string_view token) noexcept
{
    if (token.empty() || token.front() < 'a' || token.front() > 'z') {
        return false;
    }
    for (const char ch : token) {
        if (!((ch >= 'a' && ch <= 'z') || ch == '\'')) {
            return false;
        }
    }
    return true;
}

bool isEnglishException(std::string_view token) noexcept
{
    return std::binary_search(kEnglishExceptions.begin(), kEnglishExceptions.end(), token);
}

std::optional<std::string_view> banglishVariant(std::string_view token) noexcept
{
    const auto it = std::lower_bound(
        kBanglishVariants.begin(), kBanglishVariants.end(), token,
        [](const auto& entry, std::string_view value) { return entry.first < value; });
    if (it != kBanglishVariants.end() && it->first == token) {
        return it->second;
    }
    return std::nullopt;
}

void replaceAll(std::string& text, std::string_view from, std::string_view to)
{
    std::string::size_type pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
}

bool isVowel(char ch) noexcept
{
    return ch == 'a' || ch == 'e' || ch == 'i' || ch == 'o' || ch == 'u';
}

std::string foldToken(std::string_view token)
{
    if (isEnglishException(token)) {
        return std::string(token);
    }
    if (const auto variant = banglishVariant(token)) {
        return std::string(*variant);
    }
    if (!isLatinToken(token)) {
        return std::string(token);
    }
    std::string t(token);
    replaceAll(t, "chh", "ch");
    replaceAll(t, "ph", "f");
    replaceAll(t, "sh", "s");
    replaceAll(t, "zh", "j");
    replaceAll(t, "z", "j");
    replaceAll(t, "hh", "h");
    if (t.size() > 3 && t.back() == 'h' && isVowel(t.at(t.size() - 2))) {
        t.pop_back();
    }
    // Collapse doubled vowels, then doubled consonants (mirror of the
    // Python regexes; note 'h', 'y', 'z' are not in the consonant set).
    std::string collapsed;
    collapsed.reserve(t.size());
    for (const char ch : t) {
        if (!collapsed.empty() && collapsed.back() == ch && isVowel(ch)) {
            continue;
        }
        collapsed.push_back(ch);
    }
    t = collapsed;
    collapsed.clear();
    constexpr std::string_view kConsonants = "bcdfgjklmnpqrstvwx";
    for (const char ch : t) {
        if (!collapsed.empty() && collapsed.back() == ch
            && kConsonants.find(ch) != std::string_view::npos) {
            continue;
        }
        collapsed.push_back(ch);
    }
    t = collapsed;
    if (const auto variant = banglishVariant(t)) {
        return std::string(*variant);
    }
    if (isEnglishException(t)) {
        return std::string(token);
    }
    return t;
}

} // namespace

QString Normalizer::banglishFoldView(const QString& normalized)
{
    if (normalized.isEmpty()) {
        return normalized;
    }
    QString out;
    out.reserve(normalized.size());
    bool first = true;
    std::string utf8Scratch;
    forEachSpaceToken(normalized, [&](QStringView token) {
        if (!first) {
            out.append(QLatin1Char(' '));
        }
        first = false;
        // Tokens are already lowercased by normalize(); non-Latin tokens
        // (Bangla script, placeholders, punctuation) pass through.
        // Surrogates anywhere in the token keep the exact old
        // toUtf8()/fromStdString() round-trip semantics.
        for (const QChar ch : token) {
            if (QChar::isSurrogate(ch.unicode())) {
                const QByteArray utf8 = token.toString().toUtf8();
                out += QString::fromStdString(foldToken(std::string_view(
                    utf8.constData(), static_cast<std::size_t>(utf8.size()))));
                return;
            }
        }
        utf8Scratch.clear();
        utf8Scratch.reserve(static_cast<std::size_t>(token.size()) * 3);
        for (const QChar ch : token) {
            const ushort u = ch.unicode();
            if (u < 0x80) {
                utf8Scratch.push_back(static_cast<char>(u));
            } else {
                // Non-ASCII token: foldToken passes it through unchanged
                // (not a Latin token, no variant/exception match is
                // possible on multi-byte UTF-8), so append it directly.
                out += token;
                return;
            }
        }
        out += QString::fromStdString(foldToken(utf8Scratch));
    });
    return out;
}

bool Normalizer::hasBanglishFoldMarkers(const QString& normalized)
{
    bool found = false;
    std::string utf8Scratch;
    forEachSpaceToken(normalized, [&](QStringView qtoken) {
        if (found) {
            return;
        }
        // Only pure-Latin tokens can carry markers; a non-ASCII token's
        // UTF-8 is never a Latin token, exception, or variant.
        utf8Scratch.clear();
        for (const QChar ch : qtoken) {
            if (QChar::isSurrogate(ch.unicode())) {
                const QByteArray utf8 = qtoken.toString().toUtf8();
                utf8Scratch.assign(utf8.constData(),
                                   static_cast<std::size_t>(utf8.size()));
                break;
            }
            if (ch.unicode() >= 0x80) {
                return;
            }
            utf8Scratch.push_back(static_cast<char>(ch.unicode()));
        }
        const std::string_view token(utf8Scratch);
        if (isEnglishException(token) || !isLatinToken(token)) {
            return;
        }
        if (banglishVariant(token).has_value()) {
            found = true;
            return;
        }
        for (const std::string_view digraph : {"chh", "ph", "sh", "zh", "z", "hh"}) {
            if (token.find(digraph) != std::string_view::npos) {
                found = true;
                return;
            }
        }
        for (std::size_t i = 1; i < token.size(); ++i) {
            if (token.at(i) == token.at(i - 1) && isVowel(token.at(i))) {
                found = true;
                return;
            }
        }
        if (token.size() > 3 && token.back() == 'h'
            && isVowel(token.at(token.size() - 2))) {
            found = true;
        }
    });
    return found;
}

} // namespace moodboost::chatguard

// SPDX-License-Identifier: GPL-3.0-or-later
#include "ContactInfoGuard.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

namespace moodboost::chatguard {
namespace {

const QString& tlds()
{
    static const QString value = QStringLiteral(
        "com|net|org|io|bd|co|uk|in|pk|np|lk|info|biz|me|tv|cc|xyz|site|online|"
        "app|dev|ai|gg|link|click|top|club|live|news|blog|shop|store|edu|gov|"
        "mil|int|asia|mobi|name|pro|travel|tech|world|today|life|fun|one|icu|"
        "buzz|ly|be|gl|gd|fm|am|to|sh|work|zone|agency|digital|media|social|"
        "chat|video|tube|watch");
    return value;
}

QString label()
{
    return QStringLiteral("[a-z0-9](?:[a-z0-9-]*[a-z0-9])?");
}

const QList<QRegularExpression>& emailPatterns()
{
    static const QList<QRegularExpression> patterns = [] {
    const QString t = tlds();
    const QString l = label();
    return QList<QRegularExpression>{
        QRegularExpression(QStringLiteral("[a-z0-9._%+\\-]+@[a-z0-9.\\-]+\\.(?:%1)\\b").arg(t)),
        QRegularExpression(
            QStringLiteral("\\b[a-z0-9._%+\\-]+\\s*(?:\\(\\s*at\\s*\\)|\\[\\s*at\\s*\\]|\\bat\\b|"
                           "অ্যাট|এট)\\s*%1\\s*(?:\\(\\s*dot\\s*\\)|\\[\\s*dot\\s*\\]|\\bdot\\b|"
                           "ডট|\\.)\\s*(?:%2)\\b")
                .arg(l, t)),
    };
    }();
    return patterns;
}

const QList<QRegularExpression>& linkPatterns()
{
    static const QList<QRegularExpression> patterns = [] {
    const QString t = tlds();
    const QString l = label();
    return QList<QRegularExpression>{
        QRegularExpression(QStringLiteral("\\b(?:https?|hxxps?|ftp)\\s*:\\s*/\\s*/\\s*\\S+")),
        QRegularExpression(QStringLiteral("\\bwww\\s*\\.\\s*\\S+")),
        QRegularExpression(
            QStringLiteral("(?<![a-z0-9@._-])%1(?:\\.%1)*\\.(?:%2)\\b(?::\\d{2,5})?(?:[/?#]\\S*)?")
                .arg(l, t)),
        QRegularExpression(
            QStringLiteral("\\b%1\\s*(?:\\(\\s*dot\\s*\\)|\\[\\s*dot\\s*\\]|\\{\\s*dot\\s*\\}|"
                           "\\bdot\\b|ডট)\\s*(?:%2)\\b")
                .arg(l, t)),
        QRegularExpression(QStringLiteral("\\b%1\\s+\\.\\s*(?:%2)\\b").arg(l, t)),
        QRegularExpression(QStringLiteral("\\b%1\\s*\\.\\s+(?:%2)\\b").arg(l, t)),
        QRegularExpression(QStringLiteral("\\b[a-z0-9][a-z0-9-]{2,}dot(?:%1)\\b").arg(t)),
        QRegularExpression(QStringLiteral(
            "(?:\\b(?:https?|hxxps?|ftp)\\s*:\\s*/\\s*/\\s*)?"
            "\\b(?:(?:25[0-5]|2[0-4]\\d|1?\\d?\\d)\\.){3}(?:25[0-5]|2[0-4]\\d|1?\\d?\\d)"
            "(?::\\d{2,5}(?:/\\S*)?|/\\S+)")),
        QRegularExpression(QStringLiteral(
            "\\b(?:telegram|whatsapp|facebook|instagram|insta|fb|tg|snapchat|"
            "discord|imo|viber|signal)\\s*(?:id|username|handle|profile|account)?"
            "\\s*[:\\-]?\\s*@?[a-z0-9][a-z0-9._]{2,}\\b")),
    };
    }();
    return patterns;
}

QString prepare(const QString& raw)
{
    // ASCII fast path: NFKC is the identity on ASCII and there are no
    // zero-width/Bengali-digit characters to fold, so only lowercasing
    // remains (shared copy when already lowercase). Clean English/Banglish
    // chat skips two allocations and the KC pass.
    bool allAscii = true;
    for (const QChar ch : raw) {
        if (ch.unicode() >= 0x80) {
            allAscii = false;
            break;
        }
    }
    if (allAscii) {
        return raw.toLower();
    }
    QString text = raw.normalized(QString::NormalizationForm_KC);
    QString out;
    out.reserve(text.size());
    for (const QChar ch : text) {
        const ushort u = ch.unicode();
        if (u == 0x200B || u == 0x200C || u == 0x200D || u == 0xFEFF || u == 0x00AD) {
            continue;
        }
        if (u >= 0x09E6 && u <= 0x09EF) {
            out.append(QChar(static_cast<ushort>('0' + (u - 0x09E6))));
        } else {
            out.append(ch);
        }
    }
    return out.toLower();
}

bool isPhoneDigits(const QString& digits, bool hasPlus)
{
    static const QRegularExpression bd(QStringLiteral("^01[3-9]\\d{8}$"));
    static const QRegularExpression bdCc(QStringLiteral("^8801[3-9]\\d{8}$"));
    static const QRegularExpression bd00(QStringLiteral("^008801[3-9]\\d{8}$"));
    static const QRegularExpression intl(QStringLiteral("^[1-9]\\d{7,14}$"));
    static const QRegularExpression intl00(QStringLiteral("^00[1-9]\\d{7,13}$"));
    return bd.match(digits).hasMatch() || bdCc.match(digits).hasMatch()
           || bd00.match(digits).hasMatch() || intl00.match(digits).hasMatch()
           || (hasPlus && intl.match(digits).hasMatch());
}

QStringList tokensOf(const QString& text)
{
    static const QRegularExpression tokenRe(
        QStringLiteral("[a-z]+|[\\x{0980}-\\x{09FF}]+|\\d+"));
    QStringList out;
    auto it = tokenRe.globalMatch(text);
    while (it.hasNext()) {
        out.append(it.next().captured(0));
    }
    return out;
}

const QSet<QString>& phoneContext()
{
    static const QSet<QString> value = {
        QStringLiteral("call"), QStringLiteral("phone"), QStringLiteral("number"),
        QStringLiteral("mobile"), QStringLiteral("whatsapp"), QStringLiteral("contact"),
        QStringLiteral("nambar"), QStringLiteral("numberta"), QStringLiteral("phonee"),
        QStringLiteral("ফোন"), QStringLiteral("নম্বর"), QStringLiteral("নাম্বার"),
        QStringLiteral("যোগাযোগ"), QStringLiteral("কল"),
    };
    return value;
}

bool hasContextBefore(const QStringList& tokens, qsizetype endExclusive)
{
    const qsizetype begin = qMax<qsizetype>(0, endExclusive - 4);
    for (qsizetype i = begin; i < endExclusive && i < tokens.size(); ++i) {
        if (phoneContext().contains(tokens.at(i))) {
            return true;
        }
    }
    return false;
}

bool digitSequenceIsPhone(const QString& text)
{
    static const QRegularExpression seqRe(
        QStringLiteral("(\\+|00)?[\\s\\-()./]*(\\d[\\d\\s\\-()./]*\\d|\\d)"));
    static const QRegularExpression dateA(
        QStringLiteral("^(?:19|20)\\d{2}[-/.]\\d{1,2}[-/.]\\d{1,2}$"));
    static const QRegularExpression dateB(
        QStringLiteral("^\\d{1,2}[-/.]\\d{1,2}[-/.](?:19|20)\\d{2}$"));
    static const QRegularExpression yearRun(QStringLiteral("^(?:19|20)\\d{6}$"));

    auto it = seqRe.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        const QString raw = match.captured(0);
        QString digits;
        for (const QChar ch : raw) {
            if (ch.isDigit()) {
                digits.append(ch);
            }
        }
        if (digits.size() < 7) {
            continue;
        }
        const QString trimmed = raw.trimmed();
        if (dateA.match(trimmed).hasMatch() || dateB.match(trimmed).hasMatch()) {
            continue;
        }
        const bool hasPlus = trimmed.startsWith(QLatin1Char('+'));
        if (isPhoneDigits(digits, hasPlus)) {
            return true;
        }
        if (digits.size() <= 15 && !yearRun.match(digits).hasMatch()) {
            const QStringList before = tokensOf(text.left(match.capturedStart(0)));
            if (hasContextBefore(before, before.size())) {
                return true;
            }
        }
    }
    return false;
}

bool wordDigitSequenceIsPhone(const QString& text)
{
    static const QHash<QString, QChar> digitWords = {
        {QStringLiteral("zero"), QLatin1Char('0')}, {QStringLiteral("oh"), QLatin1Char('0')},
        {QStringLiteral("one"), QLatin1Char('1')}, {QStringLiteral("two"), QLatin1Char('2')},
        {QStringLiteral("three"), QLatin1Char('3')}, {QStringLiteral("four"), QLatin1Char('4')},
        {QStringLiteral("five"), QLatin1Char('5')}, {QStringLiteral("six"), QLatin1Char('6')},
        {QStringLiteral("seven"), QLatin1Char('7')}, {QStringLiteral("eight"), QLatin1Char('8')},
        {QStringLiteral("nine"), QLatin1Char('9')},
        {QStringLiteral("শূন্য"), QLatin1Char('0')}, {QStringLiteral("এক"), QLatin1Char('1')},
        {QStringLiteral("দুই"), QLatin1Char('2')}, {QStringLiteral("তিন"), QLatin1Char('3')},
        {QStringLiteral("চার"), QLatin1Char('4')}, {QStringLiteral("পাঁচ"), QLatin1Char('5')},
        {QStringLiteral("ছয়"), QLatin1Char('6')}, {QStringLiteral("সাত"), QLatin1Char('7')},
        {QStringLiteral("আট"), QLatin1Char('8')}, {QStringLiteral("নয়"), QLatin1Char('9')},
        {QStringLiteral("shunno"), QLatin1Char('0')}, {QStringLiteral("shuno"), QLatin1Char('0')},
        {QStringLiteral("ek"), QLatin1Char('1')}, {QStringLiteral("dui"), QLatin1Char('2')},
        {QStringLiteral("tin"), QLatin1Char('3')}, {QStringLiteral("char"), QLatin1Char('4')},
        {QStringLiteral("panch"), QLatin1Char('5')}, {QStringLiteral("pach"), QLatin1Char('5')},
        {QStringLiteral("choy"), QLatin1Char('6')}, {QStringLiteral("choi"), QLatin1Char('6')},
        {QStringLiteral("shat"), QLatin1Char('7')}, {QStringLiteral("saat"), QLatin1Char('7')},
        {QStringLiteral("at"), QLatin1Char('8')}, {QStringLiteral("aat"), QLatin1Char('8')},
        {QStringLiteral("noy"), QLatin1Char('9')}, {QStringLiteral("noi"), QLatin1Char('9')},
    };

    const QStringList tokens = tokensOf(text);
    QString seq;
    qsizetype seqStart = 0;
    const auto flush = [&]() {
        if (seq.size() < 7) {
            return false;
        }
        if (isPhoneDigits(seq, false)
            || isPhoneDigits(QStringLiteral("880") + seq, false)) {
            return true;
        }
        return seq.size() <= 15 && hasContextBefore(tokens, seqStart);
    };
    for (qsizetype i = 0; i <= tokens.size(); ++i) {
        std::optional<QChar> digit;
        if (i < tokens.size()) {
            const QString& tok = tokens.at(i);
            const auto found = digitWords.constFind(tok);
            if (found != digitWords.constEnd()) {
                digit = found.value();
            } else if (tok.size() == 1 && tok.at(0).isDigit()) {
                digit = tok.at(0);
            }
        }
        if (digit.has_value()) {
            if (seq.isEmpty()) {
                seqStart = i;
            }
            seq.append(*digit);
        } else {
            if (flush()) {
                return true;
            }
            seq.clear();
        }
    }
    return false;
}

ModerationResult blockResult(const char* reason)
{
    return ModerationResult{Action::Block, 1.0f, kStageFastRules, QString::fromLatin1(reason)};
}

} // namespace

std::optional<ModerationResult> ContactInfoGuard::evaluate(const QString& rawText)
{
    if (QStringView(rawText).trimmed().isEmpty()) {
        return std::nullopt;
    }
    const QString text = prepare(rawText);

    // Cheap marker gate: no dot/@/digit/digit-word/platform keyword means
    // no contact info is possible; clean chat pays one linear scan only.
    static const QRegularExpression markerRe(QStringLiteral(
        "[.@0-9]|dot(?:com|net|org|io|bd|co|me|info|xyz|site|online|app|dev|ai|gg|link)|\\b(?:dot|at|zero|one|two|three|four|five|six|seven|eight|nine|"
        "shunno|shuno|ek|dui|tin|char|panch|pach|choy|choi|shat|saat|aat|noy|noi|"
        "telegram|whatsapp|facebook|instagram|insta|fb|tg|snapchat|discord|imo|"
        "viber|signal|www|https?|hxxps?)\\b|"
        "শূন্য|এক|দুই|তিন|চার|পাঁচ|ছয়|সাত|আট|নয়|ডট|অ্যাট"));
    if (!markerRe.match(text).hasMatch()) {
        return std::nullopt;
    }

    for (const QRegularExpression& pattern : emailPatterns()) {
        if (pattern.match(text).hasMatch()) {
            return blockResult(kReasonContactEmail);
        }
    }
    for (const QRegularExpression& pattern : linkPatterns()) {
        if (pattern.match(text).hasMatch()) {
            return blockResult(kReasonContactLink);
        }
    }
    if (digitSequenceIsPhone(text) || wordDigitSequenceIsPhone(text)) {
        return blockResult(kReasonContactPhone);
    }
    return std::nullopt;
}

} // namespace moodboost::chatguard

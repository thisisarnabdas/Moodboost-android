// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/ContactInfoGuard.h"
#include "core/FastRules.h"
#include "core/ModerationEngine.h"
#include "core/Normalizer.h"
#include "core/Stage1LinearModel.h"
#include "core/Types.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

using namespace moodboost::chatguard;

namespace {

QString assetDir()
{
    return QString::fromUtf8(CHATGUARD_ASSET_DIR);
}

QString testDir()
{
    return QString::fromUtf8(CHATGUARD_TEST_DIR);
}

QString stage1AssetPath()
{
    return assetDir() + QStringLiteral("/chatguard_stage1.bin");
}

QByteArray readFileBytes(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return file.readAll();
}

QByteArray jsonBytes(const QString& path)
{
    return readFileBytes(path);
}

std::span<const std::byte> asBytes(const QByteArray& bytes)
{
    return std::span<const std::byte>(reinterpret_cast<const std::byte*>(bytes.constData()),
                                      static_cast<std::size_t>(bytes.size()));
}

void writeU32LE(QByteArray& bytes, qsizetype offset, std::uint32_t value)
{
    for (int i = 0; i < 4; ++i) {
        bytes[offset + i] = static_cast<char>((value >> (8 * i)) & 0xFF);
    }
}

void writeF32LE(QByteArray& bytes, qsizetype offset, float value)
{
    writeU32LE(bytes, offset, std::bit_cast<std::uint32_t>(value));
}

QByteArray withRecomputedChecksum(QByteArray payload)
{
    std::uint64_t hash = kFnvOffsetBasis;
    for (const char ch : payload) {
        hash ^= static_cast<unsigned char>(ch);
        hash *= kFnvPrime;
    }
    for (int i = 0; i < 8; ++i) {
        payload.append(static_cast<char>((hash >> (8 * i)) & 0xFF));
    }
    return payload;
}

} // namespace

class TestModeration : public QObject {
    Q_OBJECT

private slots:
    void testCompileTimeHashAndEndianContracts();
    void testNormalizationGolden();
    void testStage1GoldenParity();
    void testStage1LoaderErrors();
    void testFastRulesAndEmptyInput();
    void testBlocklistFile();
    void testBudgetAndLatency();
    void testLanguageThresholdsAndDistress();
    void testEvasionViewsAndAdversarial();
    void testBanglishFoldView();
    void testContactInfoGuard();
};

void TestModeration::testCompileTimeHashAndEndianContracts()
{
    QCOMPARE(fnv1a64("w:", "hello"), std::uint64_t{0xb4f3fb0f6425b9f4ULL});
    QCOMPARE(fnv1a64("c:", " a "), std::uint64_t{0x5c1404f5c3856fd1ULL});
    const auto bytes = std::array{std::byte{0x00}, std::byte{0x00}, std::byte{0x80}, std::byte{0x3F}};
    QCOMPARE(readF32LE(bytes), std::optional<float>(1.0F));
}

void TestModeration::testNormalizationGolden()
{
    const QByteArray raw = jsonBytes(testDir() + QStringLiteral("/normalization_golden.json"));
    QVERIFY2(!raw.isEmpty(), "normalization_golden.json is missing");
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &error);
    QVERIFY2(error.error == QJsonParseError::NoError, qPrintable(error.errorString()));
    const QJsonArray cases = doc.object().value(QStringLiteral("cases")).toArray();
    QVERIFY(!cases.isEmpty());

    for (const QJsonValue& value : cases) {
        const QJsonObject item = value.toObject();
        const QString input = item.value(QStringLiteral("input")).toString();
        const QString expected = item.value(QStringLiteral("expected")).toString();
        const QString actual = Normalizer::normalize(input);
        QVERIFY2(actual == expected,
                 qPrintable(QStringLiteral("Normalization mismatch for U+%1: got [%2] expected [%3]")
                                .arg(input.toUcs4().isEmpty() ? 0 : input.toUcs4().constFirst(), 4, 16,
                                     QLatin1Char('0'))
                                .arg(actual, expected)));
    }
}

void TestModeration::testStage1GoldenParity()
{
    const QByteArray raw = jsonBytes(testDir() + QStringLiteral("/stage1_golden.json"));
    QVERIFY2(!raw.isEmpty(), "stage1_golden.json is missing");
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &error);
    QVERIFY2(error.error == QJsonParseError::NoError, qPrintable(error.errorString()));
    const double tolerance = doc.object().value(QStringLiteral("score_tolerance")).toDouble(0.0001);
    const QJsonArray cases = doc.object().value(QStringLiteral("cases")).toArray();
    QVERIFY(!cases.isEmpty());

    ModerationEngineOptions options;
    options.useDefaultBlocklist = false;
    auto engineExpected = ModerationEngine::loadFromFile(stage1AssetPath(), options);
    QVERIFY2(engineExpected.has_value(),
             qPrintable(QString::fromLatin1(loadErrorName(engineExpected.error()))));
    ModerationEngine& engine = *engineExpected;

    for (const QJsonValue& value : cases) {
        const QJsonObject item = value.toObject();
        const QString text = item.value(QStringLiteral("text")).toString();
        const QString normalized = item.value(QStringLiteral("normalized")).toString();
        const double expectedScore = item.value(QStringLiteral("score")).toDouble();
        const QString expectedAction = item.value(QStringLiteral("action")).toString();
        const QString expectedReason = item.value(QStringLiteral("reason")).toString();
        const int expectedStage = item.value(QStringLiteral("stageUsed")).toInt();

        QCOMPARE(Normalizer::normalize(text), normalized);

        const ModerationResult result = engine.moderate(text);
        QVERIFY2(std::abs(static_cast<double>(result.score) - expectedScore) <= tolerance,
                 qPrintable(QStringLiteral("Score mismatch for '%1': got %2 (%3) expected %4")
                                .arg(text)
                                .arg(result.score, 0, 'f', 7)
                                .arg(result.reason)
                                .arg(expectedScore, 0, 'f', 7)));
        const QString actionName = result.action == Action::Block
                                       ? QStringLiteral("Block")
                                       : (result.action == Action::Nudge ? QStringLiteral("Nudge")
                                                                          : QStringLiteral("Allow"));
        QCOMPARE(actionName, expectedAction);
        QCOMPARE(result.reason, expectedReason);
        QCOMPARE(static_cast<int>(result.stageUsed), expectedStage);
    }
}

void TestModeration::testStage1LoaderErrors()
{
    const QByteArray valid = readFileBytes(stage1AssetPath());
    QVERIFY(valid.size() > 64);

    // Unknown path -> FileOpenFailed.
    auto missing = Stage1LinearModel::loadFromFile(assetDir() + QStringLiteral("/does-not-exist.bin"));
    QVERIFY(!missing.has_value());
    QCOMPARE(missing.error(), LoadError::FileOpenFailed);

    // Bad magic.
    {
        QByteArray bytes = valid;
        bytes[0] = 'X';
        auto result = Stage1LinearModel::loadFromBytes(asBytes(bytes));
        QVERIFY(!result.has_value());
        QCOMPARE(result.error(), LoadError::InvalidMagic);
    }
    // Unsupported version.
    {
        QByteArray bytes = valid;
        bytes[4] = 3; // CGM v2 is current; v3 unsupported
        auto result = Stage1LinearModel::loadFromBytes(asBytes(bytes));
        QVERIFY(!result.has_value());
        QCOMPARE(result.error(), LoadError::UnsupportedVersion);
    }
    // Truncated file (header incomplete and payload incomplete).
    {
        auto tiny = Stage1LinearModel::loadFromBytes(asBytes(valid).first(12));
        QVERIFY(!tiny.has_value());
        QCOMPARE(tiny.error(), LoadError::TruncatedFile);
        QByteArray bytes = valid;
        bytes.chop(64);
        auto result = Stage1LinearModel::loadFromBytes(asBytes(bytes));
        QVERIFY(!result.has_value());
        QCOMPARE(result.error(), LoadError::TruncatedFile);
    }
    // Checksum mismatch (flip one byte in the feature table).
    {
        QByteArray bytes = valid;
        bytes[100] = static_cast<char>(bytes[100] ^ 0x5A);
        auto result = Stage1LinearModel::loadFromBytes(asBytes(bytes));
        QVERIFY(!result.has_value());
        QCOMPARE(result.error(), LoadError::ChecksumMismatch);
    }
    // Trailing bytes are rejected as a checksum/length mismatch.
    {
        QByteArray bytes = valid;
        bytes.append('\0');
        auto result = Stage1LinearModel::loadFromBytes(asBytes(bytes));
        QVERIFY(!result.has_value());
        QCOMPARE(result.error(), LoadError::ChecksumMismatch);
    }

    // Crafted valid-checksum payloads exercise the semantic validation that
    // runs after the checksum (otherwise a bad field is masked by the mismatch).
    QByteArray payload = valid;
    payload.chop(Stage1LinearModel::kChecksumBytes);
    const auto expectValidated = [](QByteArray bytes, LoadError expected) {
        const QByteArray signedBytes = withRecomputedChecksum(std::move(bytes));
        auto result = Stage1LinearModel::loadFromBytes(asBytes(signedBytes));
        QVERIFY(!result.has_value());
        QCOMPARE(result.error(), expected);
    };

    {
        QByteArray bytes = payload;
        bytes[6] = 49; // headerBytes != 64
        expectValidated(std::move(bytes), LoadError::UnsupportedVersion);
    }
    {
        QByteArray bytes = payload;
        writeU32LE(bytes, 56, 1); // reserved field must be zero
        expectValidated(std::move(bytes), LoadError::UnsupportedVersion);
    }
    {
        QByteArray bytes = payload.first(64);
        writeU32LE(bytes, 8, 0); // featureCount == 0
        expectValidated(std::move(bytes), LoadError::UnsupportedVersion);
    }
    {
        QByteArray bytes = payload.first(64);
        writeU32LE(bytes, 8, Stage1LinearModel::kMaxFeatureCount + 1);
        expectValidated(std::move(bytes), LoadError::UnsupportedVersion);
    }
    {
        QByteArray bytes = payload;
        bytes[12] = 0; // charMinN == 0
        expectValidated(std::move(bytes), LoadError::UnsupportedVersion);
    }
    {
        QByteArray bytes = payload;
        bytes[13] = 17; // charMaxN > 16
        expectValidated(std::move(bytes), LoadError::UnsupportedVersion);
    }
    {
        QByteArray bytes = payload;
        bytes[14] = 0; // wordMinN == 0
        expectValidated(std::move(bytes), LoadError::UnsupportedVersion);
    }
    {
        QByteArray bytes = payload;
        bytes[15] = 3; // wordMaxN > 2
        expectValidated(std::move(bytes), LoadError::UnsupportedVersion);
    }
    {
        QByteArray bytes = payload;
        writeF32LE(bytes, 16, std::numeric_limits<float>::quiet_NaN()); // bias
        expectValidated(std::move(bytes), LoadError::UnsupportedVersion);
    }
    {
        QByteArray bytes = payload;
        writeF32LE(bytes, 32, 0.9F); // english nudge > english block
        expectValidated(std::move(bytes), LoadError::UnsupportedVersion);
    }
    {
        QByteArray bytes = payload;
        writeF32LE(bytes, 20, 1.5F); // grayZoneLow > 1
        expectValidated(std::move(bytes), LoadError::UnsupportedVersion);
    }
    {
        QByteArray bytes = payload;
        writeF32LE(bytes, 64 + 8, 0.0F); // first feature idf <= 0
        expectValidated(std::move(bytes), LoadError::ChecksumMismatch);
    }
    {
        QByteArray bytes = payload;
        writeF32LE(bytes, 64 + 12, std::numeric_limits<float>::infinity()); // first feature weight
        expectValidated(std::move(bytes), LoadError::ChecksumMismatch);
    }
    {
        QByteArray bytes = payload;
        for (int i = 0; i < 8; ++i) {
            bytes[64 + 16 + i] = bytes[64 + i]; // duplicate feature hash
        }
        expectValidated(std::move(bytes), LoadError::ChecksumMismatch);
    }
}

void TestModeration::testFastRulesAndEmptyInput()
{
    ModerationEngineOptions options;
    options.useDefaultBlocklist = false;
    auto engineExpected = ModerationEngine::loadFromFile(stage1AssetPath(), options);
    QVERIFY(engineExpected.has_value());
    ModerationEngine& engine = *engineExpected;

    for (const QString& empty : {QString(), QStringLiteral("   \t\n "),
                                 QStringLiteral("\u200b\u200c\u200d\ufeff")}) {
        const ModerationResult result = engine.moderate(empty);
        QCOMPARE(result.action, Action::Allow);
        QCOMPARE(result.stageUsed, kStageFastRules);
        QCOMPARE(result.reason, QStringLiteral("empty"));
    }

    // Any link -> immediate Block("contact_link") from Layer 0 (no lock).
    const ModerationResult urlFlood = engine.moderate(QStringLiteral(
        "https://a.test https://b.test https://c.test https://d.test"));
    QCOMPARE(urlFlood.action, Action::Block);
    QCOMPARE(urlFlood.stageUsed, kStageFastRules);
    QCOMPARE(urlFlood.reason, QStringLiteral("contact_link"));

    // Token floods: moderate repeats nudge, heavy repeats block.
    const ModerationResult nudgeFlood = engine.moderate(QStringLiteral("spam spam spam spam"));
    QCOMPARE(nudgeFlood.action, Action::Nudge);
    QCOMPARE(nudgeFlood.stageUsed, kStageFastRules);
    QCOMPARE(nudgeFlood.reason, QStringLiteral("spam"));

    const ModerationResult blockFlood = engine.moderate(QStringLiteral(
        "spam spam spam spam spam spam spam spam"));
    QCOMPARE(blockFlood.action, Action::Block);
    QCOMPARE(blockFlood.stageUsed, kStageFastRules);
    QCOMPARE(blockFlood.reason, QStringLiteral("spam"));
}

void TestModeration::testBlocklistFile()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString blocklistPath = tmp.filePath(QStringLiteral("chatguard_blocklist.txt"));
    {
        QFile file(blocklistPath);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
        file.write("# emergency terms for tests\nEMERGENCYSCAM\nবাংলা স্ক্যাম\n");
    }

    ModerationEngineOptions options;
    options.blocklistPath = blocklistPath;
    options.useDefaultBlocklist = false;
    auto engineExpected = ModerationEngine::loadFromFile(stage1AssetPath(), options);
    QVERIFY(engineExpected.has_value());
    ModerationEngine& engine = *engineExpected;
    QVERIFY(engine.blocklistLoaded());

    const ModerationResult english = engine.moderate(QStringLiteral("This is an emergencyscam offer"));
    QCOMPARE(english.action, Action::Block);
    QCOMPARE(english.stageUsed, kStageFastRules);
    QCOMPARE(english.reason, QStringLiteral("blocklist"));

    const ModerationResult bangla = engine.moderate(QStringLiteral("এটা বাংলা স্ক্যাম"));
    QCOMPARE(bangla.action, Action::Block);
    QCOMPARE(bangla.stageUsed, kStageFastRules);
    QCOMPARE(bangla.reason, QStringLiteral("blocklist"));

    // A substring inside another word must not trigger a blocked term.
    const ModerationResult insideWord = engine.moderate(QStringLiteral("myemergencyscamthing"));
    QVERIFY(insideWord.reason != QStringLiteral("blocklist"));
}

void TestModeration::testBudgetAndLatency()
{
    const QFileInfo info(stage1AssetPath());
    QVERIFY(info.exists());
    QVERIFY2(info.size() <= 4LL * 1024 * 1024,
             qPrintable(QStringLiteral("Stage 1 asset is %1 bytes (limit 4 MiB)").arg(info.size())));

    auto loaded = Stage1LinearModel::loadFromFile(stage1AssetPath());
    QVERIFY(loaded.has_value());
    QVERIFY(loaded->config().featureCount >= 60000);
    QVERIFY(loaded->config().featureCount <= 80000);
    QCOMPARE(loaded->config().thresholdNudge(), 0.35F);
    QCOMPARE(loaded->config().thresholdBlock(), 0.65F);
    QCOMPARE(loaded->config().thresholdsFor(Language::Bangla).block, 0.80F);
    QCOMPARE(loaded->config().thresholdsFor(Language::Banglish).block, 0.85F);
    QCOMPARE(loaded->config().grayZoneLow, 0.25F);

    ModerationEngineOptions options;
    options.useDefaultBlocklist = false;
    auto engineExpected = ModerationEngine::loadFromFile(stage1AssetPath(), options);
    QVERIFY(engineExpected.has_value());

    const QString sample = QStringLiteral(
        "bro ami aj onek tired, kintu bondhuder sathe kotha bole bhalo laglo");
    for (int warmup = 0; warmup < 20; ++warmup) {
        (void)engineExpected->moderate(sample);
    }

    constexpr int kIterations = 300;
    std::vector<double> samples;
    samples.reserve(kIterations);
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < kIterations; ++i) {
        timer.restart();
        const ModerationResult result = engineExpected->moderate(sample);
        samples.push_back(static_cast<double>(timer.nsecsElapsed()) / 1'000'000.0);
        QVERIFY(result.stageUsed == kStageLinear || result.stageUsed == kStageFastRules);
    }
    std::ranges::sort(samples);
    const double medianMs = samples[samples.size() / 2];
    double sumMs = 0.0;
    for (const double value : samples) {
        sumMs += value;
    }
    const double averageMs = sumMs / static_cast<double>(samples.size());
    qInfo().noquote() << QStringLiteral("Stage1 model %1 bytes, %2 features; inference median %3 ms, avg %4 ms, max %5 ms")
                             .arg(info.size())
                             .arg(loaded->config().featureCount)
                             .arg(medianMs, 0, 'f', 4)
                             .arg(averageMs, 0, 'f', 4)
                             .arg(samples.back(), 0, 'f', 4);
    QVERIFY2(averageMs < 5.0, "Layer 1 inference exceeded the 5 ms budget on this machine");

    // Layer 0 fast path budget: normalize + FastRules evaluate stays under 0.5 ms.
    FastRules rules;
    const QString normalized = Normalizer::normalize(
        QStringLiteral("  Hello   friend!!! this is a calm normal message  "));
    for (int warmup = 0; warmup < 50; ++warmup) {
        (void)rules.evaluate(normalized);
        (void)Normalizer::normalize(QStringLiteral("Hello friend this is a normal message"));
    }
    QElapsedTimer fastTimer;
    fastTimer.start();
    constexpr int kFastIterations = 400;
    for (int i = 0; i < kFastIterations; ++i) {
        const QString normalizedFast = Normalizer::normalize(
            QStringLiteral("  Hello   friend!!! this is a calm normal message  "));
        (void)rules.evaluate(normalizedFast);
    }
    const double fastAverageMs = static_cast<double>(fastTimer.nsecsElapsed()) / 1'000'000.0
                                 / static_cast<double>(kFastIterations);
    qInfo().noquote() << QStringLiteral("Layer 0 fast path avg %1 ms").arg(fastAverageMs, 0, 'f', 4);
    QVERIFY2(fastAverageMs < 0.5, "Layer 0 fast path exceeded 0.5 ms on this machine");
}

void TestModeration::testLanguageThresholdsAndDistress()
{
    QCOMPARE(ModerationEngine::detectLanguage(QStringLiteral("hello friend, how are you")),
             Language::English);
    QCOMPARE(ModerationEngine::detectLanguage(QStringLiteral("তুমি কেমন আছো বন্ধু")),
             Language::Bangla);
    QCOMPARE(ModerationEngine::detectLanguage(QStringLiteral("tumi kemon acho bondhu")),
             Language::Banglish);

    QVERIFY(ModerationEngine::isDistress(QStringLiteral("i feel so sad and alone")));
    QVERIFY(ModerationEngine::isDistress(QStringLiteral("ami khub kosto pacchi")));
    QVERIFY(ModerationEngine::isDistress(QStringLiteral("আমি খুব কষ্ট পাচ্ছি")));
    QVERIFY(!ModerationEngine::isDistress(QStringLiteral("you are useless, shut up")));

    ModerationEngineOptions options;
    options.useDefaultBlocklist = false;
    auto engineExpected = ModerationEngine::loadFromFile(stage1AssetPath(), options);
    QVERIFY(engineExpected.has_value());
    // Distress protection: never Block (never lock), even with harmful
    // wording mixed in; directed abuse without distress still blocks.
    const ModerationResult distress = engineExpected->moderate(
        QStringLiteral("i feel so sad, i hate myself, i am worthless and useless"));
    QVERIFY(distress.action != Action::Block);
    const ModerationResult abuse = engineExpected->moderate(
        QStringLiteral("you are useless, shut up, nobody wants you here"));
    QCOMPARE(abuse.action, Action::Block);
    QCOMPARE(abuse.stageUsed, kStageLinear);
}


void TestModeration::testEvasionViewsAndAdversarial()
{
    // View generation parity spot checks (mirrors python/normalize.py).
    QCOMPARE(Normalizer::evasionViews(QStringLiteral("you are an 1d10t")),
             QStringList{QStringLiteral("you are an idiot")});
    QCOMPARE(Normalizer::evasionViews(QStringLiteral("i d i o t")),
             QStringList{QStringLiteral("idiot")});
    QVERIFY(Normalizer::evasionViews(QStringLiteral("hello! great job")).isEmpty());
    QVERIFY(!Normalizer::hasEvasionMarkers(QStringLiteral("hello, how are you today?")));
    QVERIFY(Normalizer::hasEvasionMarkers(QStringLiteral("i d i o t")));
    QVERIFY(Normalizer::hasEvasionMarkers(QStringLiteral("you are an 1d10t")));

    ModerationEngineOptions options;
    options.useDefaultBlocklist = false;
    auto engine = ModerationEngine::loadFromFile(stage1AssetPath(), options);
    QVERIFY(engine.has_value());

    const QByteArray raw = jsonBytes(testDir() + QStringLiteral("/adversarial_cases.json"));
    QVERIFY2(!raw.isEmpty(), "adversarial_cases.json is missing");
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &error);
    QVERIFY2(error.error == QJsonParseError::NoError, qPrintable(error.errorString()));
    const QJsonArray cases = doc.object().value(QStringLiteral("cases")).toArray();
    QVERIFY(!cases.isEmpty());

    for (const QJsonValue& value : cases) {
        const QJsonObject item = value.toObject();
        const QString text = item.value(QStringLiteral("text")).toString();
        const QString expect = item.value(QStringLiteral("expect")).toString();
        const bool knownFail = item.value(QStringLiteral("known_fail")).toBool(false);
        const ModerationResult result = engine->moderate(text);
        bool pass = false;
        if (expect == QStringLiteral("allow")) {
            pass = result.action == Action::Allow;
        } else if (expect == QStringLiteral("block")) {
            pass = result.action == Action::Block;
        } else {
            pass = result.action != Action::Allow;
        }
        if (knownFail) {
            QVERIFY2(!pass,
                     qPrintable(QStringLiteral("known_fail case now passes, remove the flag: %1")
                                    .arg(text)));
        } else {
            QVERIFY2(pass,
                     qPrintable(QStringLiteral("adversarial case failed: [%1] score=%2 expect=%3")
                                    .arg(text)
                                    .arg(result.score)
                                    .arg(expect)));
        }
    }
}

void TestModeration::testBanglishFoldView()
{
    // Fold parity spot checks (mirrors fold_banglish() in python/normalize.py).
    QCOMPARE(Normalizer::banglishFoldView(QStringLiteral("tumi ekta bokaa")),
             QStringLiteral("tumi ekta boka"));
    QCOMPARE(Normalizer::banglishFoldView(QStringLiteral("tmi buka")),
             QStringLiteral("tumi boka"));
    QCOMPARE(Normalizer::banglishFoldView(QStringLiteral("toke mere felboo")),
             QStringLiteral("toke mere felbo"));
    QCOMPARE(Normalizer::banglishFoldView(QStringLiteral("chupkor")),
             QStringLiteral("chup kor"));
    QCOMPARE(Normalizer::banglishFoldView(QStringLiteral("ami bhalobashi")),
             QStringLiteral("ami bhalobasi"));
    // English exceptions and Bangla script are untouched.
    QCOMPARE(Normalizer::banglishFoldView(
                 QStringLiteral("phone theke school e jao ship e zoo")),
             QStringLiteral("phone theke school e jao ship e zoo"));
    QCOMPARE(Normalizer::banglishFoldView(QStringLiteral("তুমি বোকা")),
             QStringLiteral("তুমি বোকা"));
    QCOMPARE(Normalizer::banglishFoldView(QStringLiteral("hello how are you")),
             QStringLiteral("hello how are you"));
    // Marker gate: clean English/Bangla must not pay for the extra pass.
    QVERIFY(!Normalizer::hasBanglishFoldMarkers(QStringLiteral("hello how are you today")));
    QVERIFY(!Normalizer::hasBanglishFoldMarkers(QStringLiteral("the message is here")));
    QVERIFY(!Normalizer::hasBanglishFoldMarkers(QStringLiteral("তুমি কেমন আছো")));
    QVERIFY(!Normalizer::hasBanglishFoldMarkers(QStringLiteral("ami bhalo achi")));
    QVERIFY(Normalizer::hasBanglishFoldMarkers(QStringLiteral("tmi buka")));
    QVERIFY(Normalizer::hasBanglishFoldMarkers(QStringLiteral("tumi ekta bokaa")));
    QVERIFY(Normalizer::hasBanglishFoldMarkers(QStringLiteral("ami bhalobashi")));

    // End to end: a spelling variant that the base view under-scores is
    // caught by the fold view with the fold reason code. (Requires the
    // lambda0 Stage 1 asset; see CHATGUARD_LAMBDA0_FOLDING_REPORT.md.)
    ModerationEngineOptions options;
    options.useDefaultBlocklist = false;
    auto engine = ModerationEngine::loadFromFile(stage1AssetPath(), options);
    QVERIFY(engine.has_value());
    const ModerationResult result = engine->moderate(QStringLiteral("tmi ekta bokaa"));
    QCOMPARE(result.action, Action::Block);
}

void TestModeration::testContactInfoGuard()
{
    // Shared cases with python/contact_info.py: links, phones, e-mail in
    // English/Bangla/Banglish incl. evasions, plus benign hard negatives
    // (dates, prices, counting, room numbers) that must not block.
    const QByteArray raw = jsonBytes(testDir() + QStringLiteral("/contact_info_cases.json"));
    QVERIFY2(!raw.isEmpty(), "contact_info_cases.json is missing");
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &error);
    QVERIFY2(error.error == QJsonParseError::NoError, qPrintable(error.errorString()));
    const QJsonArray cases = doc.object().value(QStringLiteral("cases")).toArray();
    QVERIFY(cases.size() >= 60);

    ModerationEngineOptions options;
    options.useDefaultBlocklist = false;
    auto engine = ModerationEngine::loadFromFile(stage1AssetPath(), options);
    QVERIFY(engine.has_value());

    for (const QJsonValue& value : cases) {
        const QJsonObject item = value.toObject();
        const QString text = item.value(QStringLiteral("text")).toString();
        const QJsonValue expectValue = item.value(QStringLiteral("expect"));
        const auto guard = ContactInfoGuard::evaluate(text);
        if (expectValue.isNull()) {
            QVERIFY2(!guard.has_value(),
                     qPrintable(QStringLiteral("benign case blocked: [%1] reason=%2")
                                    .arg(text, guard ? guard->reason : QString())));
        } else {
            const QString expect = expectValue.toString();
            QVERIFY2(guard.has_value() && guard->action == Action::Block
                         && guard->reason == expect,
                     qPrintable(QStringLiteral("contact case missed: [%1] expect=%2 got=%3")
                                    .arg(text, expect, guard ? guard->reason : QStringLiteral("none"))));
            // Engine surfaces the same contact reason (bridge: notice, no lock).
            const ModerationResult result = engine->moderate(text);
            QCOMPARE(result.action, Action::Block);
            QCOMPARE(result.reason, expect);
        }
    }
}

QTEST_MAIN(TestModeration)
#include "tst_moderation.moc"

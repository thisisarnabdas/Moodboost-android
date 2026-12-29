// SPDX-License-Identifier: GPL-3.0-or-later
// Host tests for the Android companion port: manifest invariants,
// shared-manager priority lanes (chat interrupts helper, latest-wins
// waiting helper, lane-switch reset, idle unload), the English gate
// and the suggestions parser. Target defined in src/ai_helpers/
// CMakeLists.txt, where both companion_core and mb_ai_helpers exist.
// Adapted from desktop ai_companion/tests/tst_companion.cpp (manager
// cases) and tests/tst_ai.cpp (gate cases); no model files needed.
#include "CompanionConfig.h"
#include "CompanionEngine.h"
#include "CompanionModelManager.h"
#include "CompanionTypes.h"

#include "ai/EnglishGate.h"
#include "ai/PromptBuilder.h"

#include <QHash>
#include <QMutex>
#include <QPair>
#include <QThread>
#include <QtTest>

#include <memory>

using namespace moodboost::companion;

namespace {

// Fake backend: "decodes" for a prompt-encoded duration while polling
// the cancellation atomic like the real engine. Prompt "<tag>:<ms>".
class FakeBackend : public CompanionBackend {
public:
    QMutex mutex;
    QList<quint64> recordIds;
    int resetCount = 0;
    int unloadCount = 0;

    void generate(quint64 requestId, const QString &prompt,
                  const GenerationParams &) override
    {
        const int ms = prompt.section(QLatin1Char(':'), 1).toInt();
        {
            QMutexLocker lock(&mutex);
            recordIds.append(requestId);
        }
        int waited = 0;
        while (waited < ms) {
            if (isCancelled(requestId)) {
                emit completed(requestId, QString(), true);
                return;
            }
            QThread::msleep(2);
            waited += 2;
        }
        emit completed(requestId,
                       QStringLiteral("reply-") + prompt.section(QLatin1Char(':'), 0, 0),
                       isCancelled(requestId));
    }
    void resetState() override
    {
        QMutexLocker lock(&mutex);
        ++resetCount;
    }
    void unloadModel() override
    {
        {
            QMutexLocker lock(&mutex);
            ++unloadCount;
        }
        emit modelUnloaded();
    }
};

struct CompletionLog {
    QList<QPair<quint64, bool>> order;
    QHash<quint64, QString> texts;
    void attach(CompanionModelManager &manager)
    {
        QObject::connect(&manager, &CompanionModelManager::completed, &manager,
                         [this](quint64 id, const QString &text, bool cancelled) {
                             order.append({id, cancelled});
                             texts.insert(id, text);
                         });
    }
    [[nodiscard]] bool has(quint64 id) const { return texts.contains(id); }
};

} // namespace

class TestCompanionAndroid : public QObject {
    Q_OBJECT
private slots:
    void manifestInvariants()
    {
        const CompanionRuntimeOptions options = CompanionRuntimeOptions::fromDefaults();
        QVERIFY(options.isValid());
        QCOMPARE(options.manifest.size(), std::size_t{5});
        QCOMPARE(options.totalSizeBytes(), config::kModelTotalSizeBytes);
        QCOMPARE(options.totalSizeBytes(), qint64{174149042});
        // Single sampler presets differ only in token budget.
        QCOMPARE(GenerationParams::chat().maxNewTokens, 400);
        QCOMPARE(GenerationParams::suggestions().maxNewTokens, 80);
        QCOMPARE(GenerationParams::helper(150).maxNewTokens, 150);
#if defined(Q_OS_ANDROID)
        QCOMPARE(CompanionEngine::kContextSize, 2048);
#endif
    }

    void chatInterruptsHelperAndHelperReruns()
    {
        auto backend = std::make_unique<FakeBackend>();
        FakeBackend *fake = backend.get();
        CompanionModelManager manager(std::move(backend));
        CompletionLog log;
        log.attach(manager);
        const quint64 helper = manager.submit(CompanionModelManager::Lane::Helper,
                                              QStringLiteral("helper:400"),
                                              GenerationParams::suggestions());
        QTest::qWait(60);
        const quint64 chat = manager.submit(CompanionModelManager::Lane::Chat,
                                            QStringLiteral("chat:60"),
                                            GenerationParams::chat());
        QTRY_VERIFY_WITH_TIMEOUT(log.has(chat) && log.has(helper), 5000);
        QCOMPARE(log.order.size(), 2);
        QCOMPARE(log.order.at(0).first, chat);
        QCOMPARE(log.order.at(1).first, helper);
        QVERIFY(!log.order.at(0).second && !log.order.at(1).second);
        QMutexLocker lock(&fake->mutex);
        QCOMPARE(fake->recordIds.count(helper), 2); // interrupted + re-run
        QCOMPARE(manager.engineInstanceCountForTesting(), 1);
    }

    void helperLatestWinsWaitingSlot()
    {
        auto backend = std::make_unique<FakeBackend>();
        FakeBackend *fake = backend.get();
        CompanionModelManager manager(std::move(backend));
        CompletionLog log;
        log.attach(manager);
        const quint64 chat = manager.submit(CompanionModelManager::Lane::Chat,
                                            QStringLiteral("chat:250"),
                                            GenerationParams::chat());
        const quint64 older = manager.submit(CompanionModelManager::Lane::Helper,
                                             QStringLiteral("older:10"),
                                             GenerationParams::suggestions());
        const quint64 newer = manager.submit(CompanionModelManager::Lane::Helper,
                                             QStringLiteral("newer:10"),
                                             GenerationParams::suggestions());
        QTRY_VERIFY_WITH_TIMEOUT(log.has(chat) && log.has(older) && log.has(newer), 5000);
        QVERIFY(log.texts.value(older).isEmpty());
        QCOMPARE(log.texts.value(newer), QStringLiteral("reply-newer"));
        QMutexLocker lock(&fake->mutex);
        QVERIFY(!fake->recordIds.contains(older));
    }

    void laneSwitchResetsStateAndIdleUnloads()
    {
        auto backend = std::make_unique<FakeBackend>();
        FakeBackend *fake = backend.get();
        CompanionModelManager manager(std::move(backend));
        manager.setIdleUnloadMsForTesting(60);
        CompletionLog log;
        log.attach(manager);
        const quint64 h = manager.submit(CompanionModelManager::Lane::Helper,
                                         QStringLiteral("helper:10"),
                                         GenerationParams::suggestions());
        QTRY_VERIFY_WITH_TIMEOUT(log.has(h), 5000);
        const quint64 c = manager.submit(CompanionModelManager::Lane::Chat,
                                         QStringLiteral("chat:10"),
                                         GenerationParams::chat());
        QTRY_VERIFY_WITH_TIMEOUT(log.has(c), 5000);
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            QMutexLocker lock(&fake->mutex);
            return fake->resetCount == 1 && fake->unloadCount >= 1;
        }(), 5000);
    }

    void englishGate()
    {
        using moodboost::EnglishGate;
        QVERIFY(EnglishGate::isEnglish(
            QStringLiteral("I feel anxious today, please help me calm down.")));
        QVERIFY(EnglishGate::isEnglish(QStringLiteral("hi")));
        QVERIFY(EnglishGate::isEnglish(QStringLiteral("I feel kharap today")));
        QVERIFY(!EnglishGate::isEnglish(QStringLiteral("আমার মন খুব খারাপ লাগছে")));
        QVERIFY(!EnglishGate::isEnglish(
            QStringLiteral("amar mon kharap lagche, ki korbo bolo")));
        QVERIFY(!EnglishGate::isEnglish(QStringLiteral("mon kharap")));
        QVERIFY(!EnglishGate::isEnglish(QStringLiteral("Estoy muy triste hoy, gracias")));
        QVERIFY(!EnglishGate::englishOnlyNotice().isEmpty());
    }

    void suggestionsPromptAndParserOrder()
    {
        const QString prompt =
            moodboost::PromptBuilder::buildSearchSuggestionsPrompt(QStringLiteral("Anxiety"));
        QVERIFY(prompt.contains(QStringLiteral("{\"suggestions\":")));
        QVERIFY(prompt.contains(QStringLiteral("Do not copy the example")));
        QStringList parsed;
        // Object shape first, then bare array, then wrapped spans.
        QVERIFY(moodboost::PromptBuilder::parseSearchSuggestionsJson(
            QStringLiteral("{\"suggestions\": [\"calm breathing\", \"sleep music\"]}"), parsed));
        QCOMPARE(parsed.size(), 2);
        QVERIFY(moodboost::PromptBuilder::parseSearchSuggestionsJson(
            QStringLiteral("[\"calm breathing\"]"), parsed));
        QVERIFY(moodboost::PromptBuilder::parseSearchSuggestionsJson(
            QStringLiteral("Here you go: {\"suggestions\": [\"ocean waves\"]}"), parsed));
        QVERIFY(!moodboost::PromptBuilder::parseSearchSuggestionsJson(
            QStringLiteral("{\"suggestions\": \"calm breathing\"}"), parsed));
        QVERIFY(!moodboost::PromptBuilder::parseSearchSuggestionsJson(
            QStringLiteral("no json at all"), parsed));
    }
};

QTEST_MAIN(TestCompanionAndroid)
#include "tst_companion_android.moc"

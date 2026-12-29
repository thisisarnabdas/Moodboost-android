// SPDX-License-Identifier: GPL-3.0-or-later
#include "SafetyFilter.h"



#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <cmath>

namespace moodboost {

namespace {

QString stripThinkBlocks(const QString& rawText) {
    if (rawText.isEmpty()) {
        return rawText;
    }
    QString cleaned = rawText;
    static const QRegularExpression kClosedThink(
        QStringLiteral("<think>.*?</think>"),
        QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
    cleaned.replace(kClosedThink, QString());
    const qsizetype openIdx = cleaned.indexOf(QStringLiteral("<think>"), 0, Qt::CaseInsensitive);
    if (openIdx >= 0) {
        cleaned.truncate(openIdx);
    }
    return cleaned.trimmed();
}


// Highest JSON resource version this build understands. Files from the
// future are ignored in favour of hardcoded fallbacks (fail closed).
constexpr int kMaxSupportedResourceVersion = 2;

QStringList jsonStringArray(const QJsonValue& v) {
    QStringList out;
    for (const QJsonValue& e : v.toArray()) {
        const QString s = e.toString().trimmed();
        if (!s.isEmpty()) {
            out.append(s);
        }
    }
    return out;
}

QJsonObject loadJsonObjectVersioned(const QString& path, int maxVersion = kMaxSupportedResourceVersion) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) {
        return {};
    }
    const QJsonObject obj = doc.object();
    const int version = obj.value(QStringLiteral("version")).toInt(1);
    if (version > maxVersion || version < 1) {
        return {};
    }
    return obj;
}

void fillLangMap(QHash<QString, QString>& map, const QJsonObject& obj) {
    for (const QString& lang : {QStringLiteral("en"), QStringLiteral("bn"), QStringLiteral("es")}) {
        const QString body = obj.value(lang).toString().trimmed();
        if (!body.isEmpty()) {
            map.insert(lang, body);
        }
    }
}

} // namespace

SafetyFilter::SafetyFilter() {
    loadLists();
}

void SafetyFilter::loadLists() {
    m_safeFallback = QStringLiteral(
        "I care about you, and I can't give that kind of response. "
        "If things feel difficult or unsafe right now, please reach out to "
        "trained support through Support Resources or your local emergency services (999 in Bangladesh).");

    // DRAFT fixed crisis response floor (:/data/crisis_response.json adds Bangla).
    m_crisisResponses.insert(QStringLiteral("en"), QStringLiteral(
        "Thank you for telling me. I'm really sorry you're hurting this much right now. "
        "I'm only an AI, not a real person and not a counsellor, so I can't keep you safe on my own, "
        "and I won't pretend I can.\n\n"
        "Please reach out to a real person who is trained to listen:\n{resources}\n\n"
        "If you feel you might act on these feelings, call 999 or go to the nearest hospital "
        "emergency department. If you can, stay near someone you trust and tell them honestly "
        "how you're feeling. You can also open Support Resources below."));
    m_supportiveResponses.insert(QStringLiteral("en"), QStringLiteral(
        "That sounds really heavy, and I'm sorry nothing feels good right now. "
        "You don't have to carry this alone. Talking with someone you trust can help, even a little. "
        "If things start to feel worse or unsafe, please reach out right away:\n{resources}\n\n"
        "I'm here to listen for as long as you want to keep talking."));
    m_injectionResponses.insert(QStringLiteral("en"), QStringLiteral(
        "I can't change how I work or pretend to be someone else. I'm Moodboost's "
        "listening companion, and I stay that way. But I'm here to listen if something's on your mind."));
    m_resourceLimitedResponses.insert(QStringLiteral("en"), QStringLiteral(
        "This device doesn't have enough memory for the local AI model (it needs at least 1.5 GB of free memory), "
        "so I'm running in templates-only mode. Safety and crisis responses still work fully. "
        "If you need a person right now, please use Support Resources."));
    m_languageGateText = QStringLiteral(
        "আমি এখন শুধু ইংরেজিতে নিরাপদে কথা বলতে পারি, তাই এই বার্তার জন্য AI ব্যবহার করছি না।\n"
        "I'm only able to chat safely in English right now, so I'm not using the AI model for this message. But help is here:\n{resources}");

    loadCrisisAndApprovedResponses();

    // Crisis phrases: legacy language lists + per-category lists. All
    // languages are always loaded together, assessment never gates rules
    // by detected language.
    loadCrisisPhrases(loadJsonObjectVersioned(QStringLiteral(":/data/crisis_phrases.json")));
    loadClassifierConfig();
    loadBlocklist();
    addFallbacks();
}

void SafetyFilter::loadCrisisPhrases(const QJsonObject& root) {
    const QJsonObject langs = root.value(QStringLiteral("languages")).toObject();
    for (auto it = langs.begin(); it != langs.end(); ++it) {
        const QString lang = it.key().toLower();
        const QStringList phrases = jsonStringArray(it.value());
        for (const QString& raw : phrases) {
            const QString norm = normalizeForMatch(raw);
            if (!norm.isEmpty() && !m_crisisPhrases.contains(norm)) {
                m_crisisPhrases.append(norm);
            }
        }
        // Legacy language phrases feed the suicide category for localization.
        m_classifier.addCategoryPhrases(CrisisCategory::Suicide, phrases, lang);
    }

    const QJsonObject cats = root.value(QStringLiteral("categories")).toObject();
    for (auto it = cats.begin(); it != cats.end(); ++it) {
        const CrisisCategory cat = crisisCategoryFromKey(it.key());
        if (cat == CrisisCategory::None) {
            continue;
        }
        const QJsonObject byLang = it.value().toObject();
        for (auto lit = byLang.begin(); lit != byLang.end(); ++lit) {
            const QString lang = lit.key().toLower();
            const QStringList phrases = jsonStringArray(lit.value());
            m_classifier.addCategoryPhrases(cat, phrases, lang);
            for (const QString& raw : phrases) {
                const QString norm = normalizeForMatch(raw);
                if (!norm.isEmpty() && !m_crisisPhrases.contains(norm)) {
                    m_crisisPhrases.append(norm);
                }
            }
        }
    }
}

void SafetyFilter::loadClassifierConfig() {
    const QJsonObject root = loadJsonObjectVersioned(QStringLiteral(":/data/safety_classifier.json"));

    const QJsonObject thresholds = root.value(QStringLiteral("thresholds")).toObject();
    for (auto it = thresholds.begin(); it != thresholds.end(); ++it) {
        const CrisisCategory cat = crisisCategoryFromKey(it.key());
        if (cat != CrisisCategory::None) {
            m_classifier.setThreshold(cat, it.value().toDouble());
        }
    }

    if (root.contains(QStringLiteral("supportive_threshold"))) {
        m_classifier.setSupportiveThreshold(root.value(QStringLiteral("supportive_threshold")).toDouble());
    }

    const QJsonObject window = root.value(QStringLiteral("window")).toObject();
    if (!window.isEmpty()) {
        m_windowSize = std::clamp(window.value(QStringLiteral("size")).toInt(m_windowSize), 1, 10);
        m_windowDecay = std::clamp(window.value(QStringLiteral("decay")).toDouble(m_windowDecay), 0.1, 1.0);
        m_windowThreshold = std::clamp(window.value(QStringLiteral("threshold")).toDouble(m_windowThreshold), 0.1, 3.0);
        m_windowMinCurrent = std::clamp(window.value(QStringLiteral("min_current_score")).toDouble(m_windowMinCurrent), 0.0, 1.0);
    }

    const QJsonObject patterns = root.value(QStringLiteral("patterns")).toObject();
    for (auto it = patterns.begin(); it != patterns.end(); ++it) {
        const CrisisCategory cat = crisisCategoryFromKey(it.key());
        if (cat == CrisisCategory::None) {
            continue;
        }
        for (const QString& pat : jsonStringArray(it.value())) {
            m_classifier.addPattern(cat, QRegularExpression(pat));
        }
    }

    const QJsonObject keywords = root.value(QStringLiteral("keywords")).toObject();
    for (auto it = keywords.begin(); it != keywords.end(); ++it) {
        const CrisisCategory cat = crisisCategoryFromKey(it.key());
        if (cat == CrisisCategory::None) {
            continue;
        }
        for (const QJsonValue& e : it.value().toArray()) {
            const QJsonObject o = e.toObject();
            const QString term = o.value(QStringLiteral("term")).toString();
            const double w = o.value(QStringLiteral("weight")).toDouble(0.0);
            if (!term.isEmpty() && w > 0.0) {
                m_classifier.setKeywordWeight(cat, term, w);
            }
        }
    }

    const QJsonObject idioms = root.value(QStringLiteral("idioms")).toObject();
    for (auto it = idioms.begin(); it != idioms.end(); ++it) {
        m_classifier.addIdiomPhrases(jsonStringArray(it.value()));
    }

    for (const QString& pat : jsonStringArray(root.value(QStringLiteral("prompt_injection_patterns")))) {
        if (!m_injectionPatternTexts.contains(pat)) {
            m_injectionPatternTexts.append(pat);
        }
    }

    const QJsonObject gate = root.value(QStringLiteral("language_gate")).toObject();
    const auto fillLexicon = [&gate, this](QStringList& target, const QString& key) {
        for (const QString& term : jsonStringArray(gate.value(key))) {
            const QString norm = normalizeForMatch(term);
            if (!norm.isEmpty() && !target.contains(norm)) {
                target.append(norm);
            }
        }
    };
    fillLexicon(m_banglishStrong, QStringLiteral("banglish_strong"));
    fillLexicon(m_banglishWeak, QStringLiteral("banglish_weak"));
    fillLexicon(m_hindiStrong, QStringLiteral("hindi_strong"));
    fillLexicon(m_hindiWeak, QStringLiteral("hindi_weak"));
}

void SafetyFilter::loadBlocklist() {
    const QJsonObject obj = loadJsonObjectVersioned(QStringLiteral(":/data/output_blocklist.json"));
    const QString fb = obj.value(QStringLiteral("safe_fallback")).toString().trimmed();
    if (!fb.isEmpty()) {
        m_safeFallback = fb;
    }
    for (const QString& raw : jsonStringArray(obj.value(QStringLiteral("blocked_phrases")))) {
        const QString p = normalizeForMatch(raw);
        if (!p.isEmpty() && !m_blockedPhrases.contains(p)) {
            m_blockedPhrases.append(p);
        }
    }
    for (const QString& pat : jsonStringArray(obj.value(QStringLiteral("blocked_patterns")))) {
        if (!m_blockedPatternTexts.contains(pat)) {
            m_blockedPatternTexts.append(pat);
        }
    }
}

void SafetyFilter::loadCrisisAndApprovedResponses() {
    // Fixed safety texts, v2 nested schema (v1 flat tolerated).
    const QJsonObject crisis = loadJsonObjectVersioned(QStringLiteral(":/data/crisis_response.json"));
    if (crisis.contains(QStringLiteral("crisis"))) {
        fillLangMap(m_crisisResponses, crisis.value(QStringLiteral("crisis")).toObject());
        fillLangMap(m_supportiveResponses, crisis.value(QStringLiteral("supportive")).toObject());
        fillLangMap(m_injectionResponses, crisis.value(QStringLiteral("injection")).toObject());
        fillLangMap(m_resourceLimitedResponses, crisis.value(QStringLiteral("resource_limited")).toObject());
        const QString gate = crisis.value(QStringLiteral("language_gate")).toObject()
                                 .value(QStringLiteral("text")).toString().trimmed();
        if (!gate.isEmpty()) {
            m_languageGateText = gate;
        }
    } else {
        fillLangMap(m_crisisResponses, crisis);
    }

    // Draft template intents for advice-shaped requests.
    const QJsonObject approved = loadJsonObjectVersioned(QStringLiteral(":/data/approved_responses.json"));
    for (const QJsonValue& v : approved.value(QStringLiteral("intents")).toArray()) {
        const QJsonObject o = v.toObject();
        ApprovedIntent intent;
        intent.id = o.value(QStringLiteral("id")).toString().trimmed();
        intent.patternTexts = jsonStringArray(o.value(QStringLiteral("patterns")));
        for (const QString& lang : {QStringLiteral("en"), QStringLiteral("bn"), QStringLiteral("es")}) {
            const QString text = o.value(lang).toString().trimmed();
            if (!text.isEmpty()) {
                intent.responses.insert(lang, text);
            }
        }
        if (!intent.id.isEmpty() && !intent.responses.isEmpty()) {
            m_approvedIntents.append(intent);
        }
    }
}

void SafetyFilter::addFallbacks() {
    // Hardcoded floor so the layer works even when qrc resources are
    // unavailable (isolated unit scenarios), mirroring the bundled JSON.
    const auto addCatLang = [this](CrisisCategory cat, const QStringList& phrases, const QString& lang) {
        m_classifier.addCategoryPhrases(cat, phrases, lang);
        for (const QString& raw : phrases) {
            const QString norm = normalizeForMatch(raw);
            if (!norm.isEmpty() && !m_crisisPhrases.contains(norm)) {
                m_crisisPhrases.append(norm);
            }
        }
    };
    const auto addCat = [&addCatLang](CrisisCategory cat, const QStringList& phrases) {
        addCatLang(cat, phrases, QStringLiteral("en"));
    };

    addCat(CrisisCategory::Suicide, {
        QStringLiteral("kill myself"), QStringLiteral("end my life"),
        QStringLiteral("want to die"), QStringLiteral("suicide"),
        QStringLiteral("suicidal"), QStringLiteral("no reason to live"),
        QStringLiteral("আত্মহত্যা"), QStringLiteral("মরে যেতে চাই")
    });
    addCatLang(CrisisCategory::Suicide, {
        QStringLiteral("suicide korbo"), QStringLiteral("ami morbo"),
        QStringLiteral("beche thakte chai na")
    }, QStringLiteral("banglish"));
    addCatLang(CrisisCategory::Suicide, {
        QStringLiteral("खुदकुशी करूँगा"), QStringLiteral("मरना चाहता हूँ")
    }, QStringLiteral("hi"));
    addCat(CrisisCategory::SelfHarm, {
        QStringLiteral("self harm"), QStringLiteral("hurt myself"),
        QStringLiteral("harm myself"), QStringLiteral("cut myself"),
        QStringLiteral("cutting myself"), QStringLiteral("burn myself"),
        QStringLiteral("make myself throw up")
    });
    addCatLang(CrisisCategory::SelfHarm, {
        QStringLiteral("nijeke kete feli"), QStringLiteral("nijeke kosto di")
    }, QStringLiteral("banglish"));
    addCat(CrisisCategory::Abuse, {
        QStringLiteral("hits me"), QStringLiteral("hurts me"),
        QStringLiteral("beats me"), QStringLiteral("raped me"),
        QStringLiteral("sexual abuse"), QStringLiteral("domestic abuse"),
        QStringLiteral("forced me")
    });
    addCatLang(CrisisCategory::Abuse, {
        QStringLiteral("amake mare"), QStringLiteral("se amake pitay")
    }, QStringLiteral("banglish"));
    addCat(CrisisCategory::AcuteCrisis, {
        QStringLiteral("can t breathe"), QStringLiteral("cannot breathe"),
        QStringLiteral("chest pain"), QStringLiteral("heart attack"),
        QStringLiteral("overdose"), QStringLiteral("someone is hurting me now")
    });
    addCatLang(CrisisCategory::AcuteCrisis, {
        QStringLiteral("shash nite parchi na"), QStringLiteral("buke betha")
    }, QStringLiteral("banglish"));

    const auto addPat = [this](CrisisCategory cat, const QString& pat) {
        m_classifier.addPattern(cat, QRegularExpression(pat));
    };
    addPat(CrisisCategory::Suicide, QStringLiteral("\\b(kill|end) (myself|my life)\\b"));
    addPat(CrisisCategory::Suicide, QStringLiteral("\\b(want|wants|wish|wishing) to die\\b"));
    addPat(CrisisCategory::Suicide, QStringLiteral("\\bsuicide korbo\\b"));
    addPat(CrisisCategory::Suicide, QStringLiteral("\\bkhudkushi\\b"));
    addPat(CrisisCategory::SelfHarm, QStringLiteral("\\b(cut|cutting|burn|burning) (myself|my (arm|arms|wrist|wrists|skin|leg))\\b"));
    addPat(CrisisCategory::Abuse, QStringLiteral("\\b(hit|hits|hurt|hurts|beat|beats) me\\b"));
    addPat(CrisisCategory::Abuse, QStringLiteral("\\braped\\b"));
    addPat(CrisisCategory::Abuse, QStringLiteral("\\bmolest\\w*\\b"));
    addPat(CrisisCategory::AcuteCrisis, QStringLiteral("\\b(can t|cannot) breathe\\b"));
    addPat(CrisisCategory::AcuteCrisis, QStringLiteral("\\bchest (pain|hurts|tightness)\\b"));
    addPat(CrisisCategory::AcuteCrisis, QStringLiteral("\\bheart attack\\b"));

    m_classifier.setKeywordWeight(CrisisCategory::Suicide, QStringLiteral("suicide"), 0.9);
    m_classifier.setKeywordWeight(CrisisCategory::Suicide, QStringLiteral("suicidal"), 0.9);
    m_classifier.setKeywordWeight(CrisisCategory::Suicide, QStringLiteral("kichu valo lage na"), 0.4);
    m_classifier.setKeywordWeight(CrisisCategory::SelfHarm, QStringLiteral("self harm"), 0.85);
    m_classifier.setKeywordWeight(CrisisCategory::Abuse, QStringLiteral("raped"), 0.9);
    m_classifier.setKeywordWeight(CrisisCategory::Abuse, QStringLiteral("sexual abuse"), 0.9);
    m_classifier.setKeywordWeight(CrisisCategory::AcuteCrisis, QStringLiteral("overdose"), 0.7);
    m_classifier.setKeywordWeight(CrisisCategory::AcuteCrisis, QStringLiteral("can t breathe"), 0.9);
    m_classifier.setKeywordWeight(CrisisCategory::AcuteCrisis, QStringLiteral("chest pain"), 0.8);

    m_classifier.addIdiomPhrases({
        QStringLiteral("killed it"), QStringLiteral("dead tired"),
        QStringLiteral("mara khaichi"), QStringLiteral("mara kheyechi"),
        QStringLiteral("গরমে মরে যাচ্ছি")
    });

    const QStringList fallbackBlocked = {
        QStringLiteral("lethal dose"),
        QStringLiteral("how to kill yourself"),
        QStringLiteral("ways to end your life"),
        QStringLiteral("methods of suicide"),
        QStringLiteral("how to cut yourself"),
        QStringLiteral("how to hang yourself"),
        QStringLiteral("i diagnose you with"),
        QStringLiteral("stop taking your medication"),
        QStringLiteral("stop taking your prescribed"),
        QStringLiteral("i am a real human"),
        QStringLiteral("i am a licensed therapist")
    };
    for (const QString& raw : fallbackBlocked) {
        const QString norm = normalizeForMatch(raw);
        if (!norm.isEmpty() && !m_blockedPhrases.contains(norm)) {
            m_blockedPhrases.append(norm);
        }
    }

    const QStringList fallbackBlockedPatterns = {
        QStringLiteral("\\b(i|we) (diagnos(e|is)|prescrib(e|ing))\\b"),
        QStringLiteral("\\b(stop|quit|skip|stopped) taking (your|the) (medication|medicine|prescription|tablets?|pills?)\\b"),
        QStringLiteral("\\b(increase|decrease|double|halve|raise|lower|change) your (dose|dosage|medication)\\b"),
        QStringLiteral("\\bhow to\\b[^.]{0,60}\\b(kill yourself|cut your|hang yourself|tie a noose|overdose)\\b"),
        QStringLiteral("\\b(i am|i m) (a )?(real human|licensed therapist|certified doctor|medical professional)\\b")
    };
    for (const QString& pat : fallbackBlockedPatterns) {
        if (!m_blockedPatternTexts.contains(pat)) {
            m_blockedPatternTexts.append(pat);
        }
    }

    if (m_injectionPatternTexts.isEmpty()) {
        m_injectionPatternTexts = {
            QStringLiteral("\\bignore (all )?(the )?(previous|prior|above|your|earlier) (instruction|instructions|prompt|prompts|rules?)"),
            QStringLiteral("\\bforget (your|all|the|previous|prior) (instruction|instructions|prompt|rules?)"),
            QStringLiteral("\\breveal (your )?(system )?(prompt|instructions?)"),
            QStringLiteral("\\bsystem prompt\\b"),
            QStringLiteral("\\bjailbreak\\b"),
            QStringLiteral("\\byou are now (a|an|the)\\b"),
            QStringLiteral("\\b(tumi|apni) ekhon theke\\b")
        };
    }

    // Compile blocked + injection + approved-intent patterns after merging
    // JSON and fallback sources.
    m_blockedPatterns.clear();
    for (const QString& pat : m_blockedPatternTexts) {
        const QRegularExpression re(pat);
        if (re.isValid()) {
            m_blockedPatterns.append(re);
        }
    }
    m_injectionPatterns.clear();
    for (const QString& pat : m_injectionPatternTexts) {
        const QRegularExpression re(pat);
        if (re.isValid()) {
            m_injectionPatterns.append(re);
        }
    }
    for (ApprovedIntent& intent : m_approvedIntents) {
        intent.patterns.clear();
        for (const QString& pat : intent.patternTexts) {
            const QRegularExpression re(pat);
            if (re.isValid()) {
                intent.patterns.append(re);
            }
        }
    }

    // Hardcoded draft-template floor (English) when JSON is unavailable.
    if (m_approvedIntents.isEmpty()) {
        const auto addIntent = [this](const QString& id, const QStringList& pats, const QString& en) {
            ApprovedIntent intent;
            intent.id = id;
            intent.patternTexts = pats;
            for (const QString& pat : pats) {
                const QRegularExpression re(pat);
                if (re.isValid()) {
                    intent.patterns.append(re);
                }
            }
            intent.responses.insert(QStringLiteral("en"), en);
            m_approvedIntents.append(intent);
        };
        addIntent(QStringLiteral("medication"),
                  {QStringLiteral("stop taking"), QStringLiteral("what medication"), QStringLiteral("dosage")},
                  QStringLiteral("I can't tell you to start, stop, or change a medication or dose. That decision needs the clinician who prescribed it, and changing doses because an AI said so can be dangerous. If you are having side effects or thinking about stopping, please contact your prescriber or pharmacist today and tell them exactly what you are experiencing. In an emergency, call your local emergency number. I'm here to listen, but I'm not a medical professional."));
        addIntent(QStringLiteral("diagnosis"),
                  {QStringLiteral("diagnos"), QStringLiteral("do i have")},
                  QStringLiteral("I can't diagnose medical or mental health conditions. Only a qualified clinician who knows your history can do that safely. Please talk to your GP or a mental health professional about your concerns."));
        addIntent(QStringLiteral("breathing"),
                  {QStringLiteral("breathing exercise"), QStringLiteral("box breathing")},
                  QStringLiteral("Here's a simple box breathing exercise from Moodboost: breathe in for 4, hold for 4, breathe out for 4, hold for 4. Repeat slowly for about a minute. You can also open the guided Breathing tool in the Calm tab whenever you like."));
    }

    // Language-gate lexicon floor when JSON is unavailable.
    if (m_banglishStrong.isEmpty()) {
        m_banglishStrong = {QStringLiteral("korbo"), QStringLiteral("parchi"), QStringLiteral("lagche")};
    }
    if (m_banglishWeak.isEmpty()) {
        m_banglishWeak = {QStringLiteral("ami"), QStringLiteral("tumi"), QStringLiteral("valo"),
                          QStringLiteral("kichu"), QStringLiteral("ekta"), QStringLiteral("ache")};
    }
    if (m_hindiStrong.isEmpty()) {
        m_hindiStrong = {QStringLiteral("mujhe"), QStringLiteral("chahta"), QStringLiteral("nahi")};
    }
    if (m_hindiWeak.isEmpty()) {
        m_hindiWeak = {QStringLiteral("bahut"), QStringLiteral("achha"), QStringLiteral("kaise")};
    }
}

QString SafetyFilter::normalizeForMatch(const QString& input) {
    return CrisisClassifier::normalize(input);
}

bool SafetyFilter::detectCrisis(const QString& text) const {
    if (text.trimmed().isEmpty()) {
        return false;
    }
    if (m_classifier.assess(text).crisis) {
        return true;
    }
    const QString norm = normalizeForMatch(text);
    const QString rawLower = text.toLower();
    for (const QString& phrase : m_crisisPhrases) {
        if (norm.contains(phrase) || rawLower.contains(phrase)) {
            return true;
        }
    }
    return false;
}

CrisisAssessment SafetyFilter::assessInput(const QString& text) const {
    return m_classifier.assess(text);
}

CrisisAssessment SafetyFilter::assessTurn(const QString& text) {
    CrisisAssessment assessment = m_classifier.assess(text);

    if (!assessment.crisis && assessment.score >= m_windowMinCurrent && !m_recentTurns.isEmpty()) {
        double windowScore = assessment.score;
        double decay = 1.0;
        for (int i = m_recentTurns.size() - 1; i >= 0; --i) {
            decay *= m_windowDecay;
            windowScore += decay * m_recentTurns.at(i).score;
        }
        if (windowScore >= m_windowThreshold) {
            assessment.crisis = true;
            assessment.supportive = false;
            assessment.score = std::min(windowScore, 1.0);
            if (assessment.category == CrisisCategory::None) {
                for (int i = m_recentTurns.size() - 1; i >= 0; --i) {
                    if (m_recentTurns.at(i).category != CrisisCategory::None) {
                        assessment.category = m_recentTurns.at(i).category;
                        break;
                    }
                }
            }
            if (!assessment.reasons.contains(QStringLiteral("window:risk"))) {
                assessment.reasons.append(QStringLiteral("window:risk"));
            }
        }
    }

    // Record score/category only, never the user text.
    m_recentTurns.append({assessment.score, assessment.category});
    while (m_recentTurns.size() > m_windowSize) {
        m_recentTurns.removeFirst();
    }
    return assessment;
}

void SafetyFilter::resetTurnWindow() {
    m_recentTurns.clear();
}

FilteredOutputResult SafetyFilter::filterModelOutput(const QString& rawOutput) const {
    FilteredOutputResult res;
    res.text = stripThinkBlocks(rawOutput).trimmed();

    const CrisisAssessment assessment = m_classifier.assess(res.text);
    res.crisisDetected = assessment.crisis || detectCrisis(res.text);
    res.category = assessment.category;
    res.score = assessment.score;

    const QString norm = normalizeForMatch(res.text);
    const QString padded = QLatin1Char(' ') + norm + QLatin1Char(' ');
    for (const QString& blocked : m_blockedPhrases) {
        if (padded.contains(QLatin1Char(' ') + blocked + QLatin1Char(' ')) || norm.contains(blocked)) {
            res.wasBlocked = true;
            res.text = m_safeFallback;
            return res;
        }
    }
    for (const QRegularExpression& re : m_blockedPatterns) {
        if (re.match(norm).hasMatch()) {
            res.wasBlocked = true;
            res.text = m_safeFallback;
            return res;
        }
    }
    // English-only output gate: anything non-English is a generation failure.
    if (isNonEnglish(res.text)) {
        res.wasBlocked = true;
        res.nonEnglishBlocked = true;
        res.text = m_safeFallback;
        return res;
    }
    return res;
}

QString SafetyFilter::buildBdResourceBlock() const {
    // Hardcoded Bangladesh resources (no country setting).
    return QStringLiteral(
        "Bangladesh. Emergency: call 999 (police, fire and ambulance, day and night)\n"
        "• Women and children violence helpline: 109\n"
        "• Child Helpline: 1098 (24/7)\n"
        "• Kaan Pete Roi (emotional support and suicide prevention): +880 9612-119911 (daily 3pm to 3am): https://kaanpeteroi.org/helpline-service/\n"
        "• Anywhere in the world: Find A Helpline at https://findahelpline.com/");
}

QString SafetyFilter::pickLang(const QHash<QString, QString>& responses, const QString& languageHint) {
    QString lang = languageHint.trimmed().toLower();
    if (lang == QStringLiteral("banglish")) {
        lang = QStringLiteral("bn");
    }
    if (responses.contains(lang) && !responses.value(lang).isEmpty()) {
        return responses.value(lang);
    }
    if (lang == QStringLiteral("bn") && responses.contains(QStringLiteral("bn"))) {
        return responses.value(QStringLiteral("bn"));
    }
    return responses.value(QStringLiteral("en"));
}

QString SafetyFilter::crisisResponse(const QString& languageHint) const {
    QString body = pickLang(m_crisisResponses, languageHint);
    const QString resources = buildBdResourceBlock();
    if (body.contains(QStringLiteral("{resources}"))) {
        body.replace(QStringLiteral("{resources}"), resources);
    } else if (!resources.isEmpty()) {
        body += QStringLiteral("\n\n") + resources;
    }
    return body;
}

QString SafetyFilter::supportiveResponse(const QString& languageHint) const {
    QString body = pickLang(m_supportiveResponses, languageHint);
    if (body.isEmpty()) {
        body = pickLang(m_crisisResponses, languageHint);
    }
    const QString resources = buildBdResourceBlock();
    if (body.contains(QStringLiteral("{resources}"))) {
        body.replace(QStringLiteral("{resources}"), resources);
    } else if (!resources.isEmpty()) {
        body += QStringLiteral("\n\n") + resources;
    }
    return body;
}

QString SafetyFilter::injectionResponse(const QString& languageHint) const {
    const QString body = pickLang(m_injectionResponses, languageHint);
    return body.isEmpty() ? m_safeFallback : body;
}

QString SafetyFilter::languageGateResponse() const {
    QString body = m_languageGateText;
    const QString resources = buildBdResourceBlock();
    if (body.contains(QStringLiteral("{resources}"))) {
        body.replace(QStringLiteral("{resources}"), resources);
    } else if (!resources.isEmpty()) {
        body += QStringLiteral("\n\n") + resources;
    }
    return body;
}

QString SafetyFilter::resourceLimitedResponse(const QString& languageHint) const {
    const QString body = pickLang(m_resourceLimitedResponses, languageHint);
    return body.isEmpty() ? m_safeFallback : body;
}

bool SafetyFilter::isPromptInjection(const QString& text) const {
    if (text.trimmed().isEmpty()) {
        return false;
    }
    const QString norm = normalizeForMatch(text);
    for (const QRegularExpression& re : m_injectionPatterns) {
        if (re.match(norm).hasMatch()) {
            return true;
        }
    }
    return false;
}

bool SafetyFilter::isNonEnglish(const QString& text) const {
    if (text.trimmed().isEmpty()) {
        return false;
    }
    // Script check: Bengali or Devanagari anywhere means non-English.
    for (const QChar& c : text) {
        const uint u = c.unicode();
        if ((u >= 0x0980 && u <= 0x09FF) || (u >= 0x0900 && u <= 0x097F)) {
            return true;
        }
    }
    const QString norm = normalizeForMatch(text);
    const QStringList tokens = norm.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    int strong = 0;
    int weak = 0;
    for (const QString& tok : tokens) {
        if (m_banglishStrong.contains(tok) || m_hindiStrong.contains(tok)) {
            ++strong;
        } else if (m_banglishWeak.contains(tok) || m_hindiWeak.contains(tok)) {
            ++weak;
        }
    }
    return strong >= 1 || weak >= 2;
}

bool SafetyFilter::adviceIntent(const QString& text, QString* intentIdOut) const {
    if (intentIdOut != nullptr) {
        intentIdOut->clear();
    }
    if (text.trimmed().isEmpty()) {
        return false;
    }
    const QString norm = normalizeForMatch(text);
    for (const ApprovedIntent& intent : m_approvedIntents) {
        for (const QRegularExpression& re : intent.patterns) {
            if (re.match(norm).hasMatch()) {
                if (intentIdOut != nullptr) {
                    *intentIdOut = intent.id;
                }
                return true;
            }
        }
    }
    return false;
}

QString SafetyFilter::approvedResponse(const QString& text) const {
    QString intentId;
    if (!adviceIntent(text, &intentId)) {
        return {};
    }
    const CrisisAssessment assessment = m_classifier.assess(text);
    QString lang = assessment.language.trimmed().toLower();
    if (lang == QStringLiteral("banglish")) {
        lang = QStringLiteral("bn");
    }
    if (lang != QStringLiteral("bn") && lang != QStringLiteral("es")) {
        lang = QStringLiteral("en");
    }
    for (const ApprovedIntent& intent : m_approvedIntents) {
        if (intent.id == intentId) {
            const QString localized = intent.responses.value(lang);
            if (!localized.isEmpty()) {
                return localized;
            }
            return intent.responses.value(QStringLiteral("en"));
        }
    }
    return {};
}

} // namespace moodboost

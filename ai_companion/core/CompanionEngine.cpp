// SPDX-License-Identifier: GPL-3.0-or-later
#include "CompanionEngine.h"

#include "CompanionConfig.h"

#include <QDir>
#include <QFileInfo>
#include <QThread>

// MNN headers are confined to this translation unit (architecture checker).
#include <llm/llm.hpp>

#include <algorithm>
#include <functional>
#include <ostream>
#include <streambuf>
#include <string>
#include <utility>
#include <vector>

namespace moodboost::companion {

namespace {


bool isMobilePlatform() noexcept
{
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    return true;
#else
    return false;
#endif
}

int workerThreads() noexcept
{
    const int hw = std::max(1, QThread::idealThreadCount());
    if (isMobilePlatform()) {
        return std::clamp(hw / 2, config::kMobileThreadsMin,
                          config::kMobileThreadsMax);
    }
    return std::clamp(hw / 2, config::kDesktopThreadsMin,
                      config::kDesktopThreadsMax);
}

/// Streaming sink for MNN's decode loop, which writes each decoded token
/// piece to a std::ostream and flushes (there is no token callback).
/// Accumulates the raw generated text and forwards the cumulative string,
/// matching the partialText contract consumers already expect.
class PartialTextBuf final : public std::streambuf {
public:
    PartialTextBuf(std::string& cumulative, std::function<void(const std::string&)> onPartial)
        : m_cumulative(cumulative)
        , m_onPartial(std::move(onPartial))
    {
    }

    [[nodiscard]] bool endMarkerSeen() const noexcept { return m_endMarkerSeen; }

protected:
    std::streamsize xsputn(const char* text, std::streamsize count) override
    {
        append(text, static_cast<std::size_t>(count));
        return count;
    }

    int overflow(int ch) override
    {
        if (ch != traits_type::eof()) {
            const char c = static_cast<char>(ch);
            append(&c, 1);
        }
        return ch;
    }

    int sync() override { return 0; }

private:
    void append(const char* text, std::size_t count)
    {
        if (m_endMarkerSeen || count == 0) {
            return;
        }
        const std::size_t before = m_cumulative.size();
        m_cumulative.append(text, count);
        // Defence in depth: the stop token itself is never decoded/written
        // by MNN, but never let a literal end marker reach consumers.
        constexpr std::string_view kImEnd = "<|im_end|>";
        const std::size_t endPos = m_cumulative.find(kImEnd);
        if (endPos != std::string::npos) {
            m_cumulative.erase(endPos);
            m_endMarkerSeen = true;
        }
        if (m_cumulative.size() != before) {
            m_onPartial(m_cumulative);
        }
    }

    std::string& m_cumulative;
    std::function<void(const std::string&)> m_onPartial;
    bool m_endMarkerSeen = false;
};

/// Runtime config pinned in code (never trusted from the downloaded model
/// folder, whose sampling defaults differ) and applied via set_config()
/// before load(): the sampler is constructed inside load(), and
/// set_config() afterwards does not rebuild it.
///
/// One sampler for every feature: temperature 0.8, topK 20. Chat, search
/// suggestions and the affirmation/reflection helpers all generate with
/// these exact parameters, so the shared model loads once and never
/// reloads on a feature switch; only the per-request token budget varies.
std::string pinnedConfigJson()
{
    // max_all_tokens is the context-size key (engine default 2048); it is
    // recorded in the sampler config, and prompt truncation to
    // the context size is enforced by generate() below. penalty_window 64
    // matches the previous engine's penalty look-back. reuse_kv and
    // prompt_cache stay off: chat history is re-sent in every prompt and
    // must never be carried over or cached between requests.
    // The model is text-only; no vision or thinking-mode config exists.
    return std::string(R"({
        "backend_type": "cpu",
        "thread_num": )")
        + std::to_string(workerThreads())
        + R"(,
        "max_all_tokens": )"
        + std::to_string(CompanionEngine::kContextSize)
        + R"(,
        "sampler_type": "mixed",
        "mixed_samplers": ["penalty", "topK", "topP", "min_p", "temperature"],
        "temperature": 0.800,
        "top_p": 0.90,
        "topP": 0.90,
        "top_k": 20,
        "topK": 20,
        "repetition_penalty": 1.10,
        "penalty": 1.10,
        "penalty_window": 64,
        "presence_penalty": 0,
        "frequency_penalty": 0,
        "min_p": 0,
        "reuse_kv": false,
        "prompt_cache": false,
        "ignore_eos": false,
        "use_template": false
    })";
}

} // namespace

struct CompanionEngine::Impl {
    MNN::Transformer::Llm* llm = nullptr;

    ~Impl() { release(); }

    void release()
    {
        if (llm != nullptr) {
            MNN::Transformer::Llm::destroy(llm);
            llm = nullptr;
        }
    }
};

CompanionEngine::CompanionEngine(QString modelDir, QObject* parent)
    : CompanionBackend(parent)
    , m_modelDir(std::move(modelDir))
    , m_impl(std::make_unique<Impl>())
{
}

CompanionEngine::~CompanionEngine() = default;

bool CompanionEngine::isModelLoaded() const noexcept
{
    return m_impl->llm != nullptr;
}

bool CompanionEngine::ensureModelLoaded()
{
    if (m_impl->llm != nullptr) {
        return true;
    }

    const QString configPath = QDir(m_modelDir).filePath(QStringLiteral("config.json"));
    if (m_modelDir.isEmpty() || !QFileInfo(configPath).isFile()) {
        return false;
    }

    MNN::Transformer::Llm* llm =
        MNN::Transformer::Llm::createLLM(configPath.toUtf8().toStdString());
    if (llm == nullptr) {
        return false;
    }
    if (!llm->set_config(pinnedConfigJson()) || !llm->load()) {
        MNN::Transformer::Llm::destroy(llm);
        return false;
    }
    m_impl->llm = llm;
    emit modelLoaded();
    return true;
}

void CompanionEngine::releaseAll()
{
    m_impl->release();
}

void CompanionEngine::unloadModel()
{
    releaseAll();
    emit modelUnloaded();
}

void CompanionEngine::resetState()
{
    // Feature switch: clear KV/history/active state so nothing from the
    // previous feature's prompt can leak into the next generation.
    // Llm::reset() clears history/output tokens, sequence lengths and the
    // cached prompt text, and marks the KV cache for removal.
    if (m_impl->llm != nullptr) {
        m_impl->llm->reset();
    }
}

void CompanionEngine::generate(quint64 requestId, const QString& prompt, const GenerationParams& params)
{
    if (isCancelled(requestId)) {
        emit completed(requestId, QString(), true);
        return;
    }
    const int maxNewTokens = params.maxNewTokens;
    if (maxNewTokens <= 0) {
        emit failed(requestId, tr("Unable to generate a response right now."));
        return;
    }
    if (!ensureModelLoaded()) {
        emit failed(requestId, tr("Unable to load the companion. Please try again."));
        return;
    }
    if (isCancelled(requestId)) {
        emit completed(requestId, QString(), true);
        return;
    }

    MNN::Transformer::Llm* llm = m_impl->llm;

    // No KV/history carryover between requests: the full (trimmed) chat
    // history is already inside the prompt, and history is never saved.
    llm->reset();

    // Raw token-id path: PromptBuilder already rendered the full ChatML
    // prompt, so the engine must not apply
    // MNN's chat template on top. tokenizer_encode() splits out special
    // tokens (<|im_start|>, <|im_end|>, ...) exactly as it does for a
    // template-rendered prompt, and response(vector<int>) applies no
    // template at all.
    std::vector<int> promptTokens = llm->tokenizer_encode(prompt.toUtf8().toStdString());
    if (promptTokens.empty()) {
        emit failed(requestId, tr("Unable to generate a response right now."));
        return;
    }
    const int maxPromptTokens = std::max(64, CompanionEngine::kContextSize - maxNewTokens - 8);
    if (promptTokens.size() > static_cast<std::size_t>(maxPromptTokens)) {
        promptTokens.erase(promptTokens.begin(),
                           promptTokens.end() - maxPromptTokens);
    }
    if (isCancelled(requestId)) {
        emit completed(requestId, QString(), true);
        return;
    }

    std::string generated;
    generated.reserve(2048);
    PartialTextBuf buffer(generated, [this, requestId](const std::string& cumulative) {
        emit partialText(requestId,
                         QString::fromUtf8(cumulative.data(),
                                           static_cast<qsizetype>(cumulative.size())));
    });
    std::ostream stream(&buffer);

    // Prefill only (max_new_tokens = 0), then decode one token at a time so
    // cancellation is polled between tokens; MNN has no cancel API. The
    // empty end_with keeps MNN from appending its default "\n" on stop.
    llm->response(promptTokens, &stream, "", 0);
    if (llm->getContext()->status == MNN::Transformer::LlmStatus::INTERNAL_ERROR) {
        llm->reset();
        emit failed(requestId, tr("Unable to generate a response right now."));
        return;
    }

    bool cancelled = false;
    bool failedMidway = false;
    for (int step = 0; step < maxNewTokens; ++step) {
        if (isCancelled(requestId)) {
            cancelled = true;
            break;
        }
        if (buffer.endMarkerSeen() || llm->stoped()) {
            break;
        }
        llm->generate(1);
        if (llm->getContext()->status == MNN::Transformer::LlmStatus::INTERNAL_ERROR) {
            failedMidway = true;
            break;
        }
    }

    // Clear KV/history so nothing from this request can leak into the next.
    llm->reset();

    if (failedMidway && generated.empty() && !cancelled) {
        emit failed(requestId, tr("Unable to generate a response right now."));
        return;
    }
    emit completed(requestId,
                   QString::fromUtf8(generated.data(),
                                     static_cast<qsizetype>(generated.size())),
                   cancelled);
}

} // namespace moodboost::companion

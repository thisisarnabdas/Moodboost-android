// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "CompanionConfig.h"

#include <QObject>
#include <QString>

#include <atomic>
#include <memory>

namespace moodboost::companion {

/// Per-request generation parameters. Only the token budget varies per
/// request: every feature (chat, search suggestions, affirmation and
/// reflection helpers) shares one sampler — temperature 0.8, topK 20 —
/// pinned in CompanionEngine.cpp at load time. A single sampler for all
/// features means the shared model never reloads on a feature switch.
struct GenerationParams {
    int maxNewTokens = 400;

    /// Companion chat.
    [[nodiscard]] static GenerationParams chat() noexcept { return {400}; }
    /// Search suggestions.
    [[nodiscard]] static GenerationParams suggestions() noexcept { return {80}; }
    /// Affirmation/reflection helpers.
    [[nodiscard]] static GenerationParams helper(int maxNewTokens) noexcept
    {
        return {maxNewTokens};
    }
};

/// Inference backend owned by CompanionModelManager on its single worker
/// thread. Abstracted so the manager's scheduling (priority lanes,
/// interruption, latest-wins, reset-on-switch) is unit-testable with a fake
/// backend and no model files. All entry points run on the worker thread;
/// cancellation is cooperative via the shared active-request atomic: the
/// manager zeroes/replaces it and the backend polls it per token.
class CompanionBackend : public QObject {
    Q_OBJECT

public:
    explicit CompanionBackend(QObject* parent = nullptr)
        : QObject(parent)
    {
    }
    ~CompanionBackend() override = default;

    void setActiveRequest(std::atomic<quint64>* requestId) noexcept
    {
        m_activeRequest = requestId;
    }

    // Worker-thread entry points (invoked via queued functors, never UI).
    // prompt is a fully rendered ChatML string (PromptBuilder output).
    virtual void generate(quint64 requestId, const QString& prompt,
                          const GenerationParams& params) = 0;
    /// Clears engine active state (KV/history) on a feature switch so no
    /// prompt state can leak between chat and helper tasks.
    virtual void resetState() = 0;
    virtual void unloadModel() = 0;

signals:
    void partialText(quint64 requestId, const QString& rawGenerated);
    void completed(quint64 requestId, const QString& rawGenerated, bool cancelled);
    void failed(quint64 requestId, const QString& genericMessage);
    void modelUnloaded();
    /// Android addition: the QML bridge exposes a `loaded` property.
    void modelLoaded();

protected:
    [[nodiscard]] bool isCancelled(quint64 requestId) const noexcept
    {
        return m_activeRequest != nullptr && m_activeRequest->load() != requestId;
    }

private:
    std::atomic<quint64>* m_activeRequest = nullptr;
};

/// MNN-LLM wrapper that lives on the manager's single worker thread.
/// All loading, tokenization, decoding and sampling happen on that thread;
/// the engine is neither thread-safe nor re-entrant (one generation at a
/// time; the manager serializes). MNN headers are confined to
/// CompanionEngine.cpp behind the pimpl below.
class CompanionEngine : public CompanionBackend {
    Q_OBJECT

public:
    // Android: 2048 (desktop 4096). AppController budgets prompts for
    // 2048 - 400 reserved; the engine truncates to match.
    static constexpr int kContextSize =
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
        config::kAndroidContextSize;
#else
        config::kDesktopContextSize;
#endif

    /// modelDir is the folder containing the model files (config.json,
    /// llm_config.json, tokenizer.mtok, llm.mnn, llm.mnn.weight). The model
    /// itself loads lazily on the first generate() call.
    explicit CompanionEngine(QString modelDir, QObject* parent = nullptr);
    ~CompanionEngine() override;

    [[nodiscard]] int contextSize() const noexcept { return kContextSize; }
    [[nodiscard]] bool isModelLoaded() const noexcept;

    void generate(quint64 requestId, const QString& prompt,
                  const GenerationParams& params) override;
    void resetState() override;
    void unloadModel() override;

private:
    struct Impl;

    bool ensureModelLoaded();
    void releaseAll();

    QString m_modelDir;
    std::unique_ptr<Impl> m_impl;
};

} // namespace moodboost::companion

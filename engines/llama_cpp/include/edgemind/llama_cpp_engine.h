#pragma once
#include "edgemind/engine.h"
#include <memory>

namespace edgemind {

class LlamaCppEngine final : public IInferenceEngine {
public:
    LlamaCppEngine();
    ~LlamaCppEngine() override;

    LlamaCppEngine(const LlamaCppEngine&) = delete;
    LlamaCppEngine& operator=(const LlamaCppEngine&) = delete;

    Status load_model(const ModelDescriptor& model) override;
    Status unload_model() override;
    bool is_loaded() const noexcept override;
    Status generate(const GenerationRequest& request,
                    const TokenCallback& on_delta) override;
    void cancel(const std::string& request_id) noexcept override;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace edgemind

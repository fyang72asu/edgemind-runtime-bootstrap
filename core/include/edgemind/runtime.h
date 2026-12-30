#pragma once
#include "edgemind/engine.h"
#include <memory>

namespace edgemind {

enum class RuntimeState { Created, Ready, ModelLoaded, Busy, Stopping, Stopped, Error };

class Runtime {
public:
    explicit Runtime(std::unique_ptr<IInferenceEngine> engine);
    ~Runtime();

    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    Status load_model(const ModelDescriptor& model);
    Status unload_model();
    Status generate(const GenerationRequest& request, const TokenCallback& on_delta);
    void cancel(const std::string& request_id) noexcept;
    void shutdown() noexcept;
    RuntimeState state() const noexcept;

private:
    std::unique_ptr<IInferenceEngine> engine_;
    RuntimeState state_{RuntimeState::Created};
};

} // namespace edgemind

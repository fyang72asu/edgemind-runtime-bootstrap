#pragma once
#include "edgemind/engine.h"
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>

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
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    RuntimeState state_{RuntimeState::Created};
    std::string loaded_model_id_;
    bool engine_model_loaded_{false};
    bool generation_active_{false};
    std::string active_request_id_;
    bool lifecycle_op_active_{false};
    bool shutdown_requested_{false};
    bool teardown_claimed_{false};
};

} // namespace edgemind

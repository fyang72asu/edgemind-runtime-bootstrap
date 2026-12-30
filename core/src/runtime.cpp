#include "edgemind/runtime.h"
#include <utility>

namespace edgemind {

Runtime::Runtime(std::unique_ptr<IInferenceEngine> engine)
    : engine_(std::move(engine)) {}

Runtime::~Runtime() { shutdown(); }

Status Runtime::load_model(const ModelDescriptor& model) {
    if (!engine_) return {ErrorCode::Internal, "Inference engine is not configured"};
    if (model.id.empty() || model.local_path.empty())
        return {ErrorCode::InvalidArgument, "Model id and local_path are required"};
    if (state_ == RuntimeState::Busy || state_ == RuntimeState::Stopping ||
        state_ == RuntimeState::Stopped)
        return {ErrorCode::Busy, "Runtime cannot load a model in the current state"};

    state_ = RuntimeState::Created;
    auto result = engine_->load_model(model);
    state_ = result.ok() ? RuntimeState::ModelLoaded : RuntimeState::Error;
    return result;
}

Status Runtime::unload_model() {
    if (!engine_) return {ErrorCode::Internal, "Inference engine is not configured"};
    if (state_ == RuntimeState::Busy)
        return {ErrorCode::Busy, "Generation is active"};
    auto result = engine_->unload_model();
    state_ = result.ok() ? RuntimeState::Ready : RuntimeState::Error;
    return result;
}

Status Runtime::generate(const GenerationRequest& request, const TokenCallback& on_delta) {
    if (!engine_) return {ErrorCode::Internal, "Inference engine is not configured"};
    if (!engine_->is_loaded())
        return {ErrorCode::NotFound, "No model is loaded"};
    if (request.request_id.empty() || request.model_id.empty() || request.messages.empty())
        return {ErrorCode::InvalidArgument, "request_id, model_id and messages are required"};
    if (state_ == RuntimeState::Busy)
        return {ErrorCode::Busy, "Runtime is already generating"};

    state_ = RuntimeState::Busy;
    auto result = engine_->generate(request, on_delta);
    state_ = result.ok() ? RuntimeState::ModelLoaded :
             (result.code == ErrorCode::Cancelled ? RuntimeState::ModelLoaded : RuntimeState::Error);
    return result;
}

void Runtime::cancel(const std::string& request_id) noexcept {
    if (engine_) engine_->cancel(request_id);
}

void Runtime::shutdown() noexcept {
    if (state_ == RuntimeState::Stopped || state_ == RuntimeState::Stopping) return;
    state_ = RuntimeState::Stopping;
    if (engine_ && engine_->is_loaded()) (void)engine_->unload_model();
    state_ = RuntimeState::Stopped;
}

RuntimeState Runtime::state() const noexcept { return state_; }

} // namespace edgemind

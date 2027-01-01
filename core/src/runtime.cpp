#include "edgemind/runtime.h"
#include <utility>

namespace edgemind {

namespace {

thread_local const Runtime* g_generate_owner = nullptr;
thread_local int g_generate_depth = 0;

class GenerateContextGuard {
public:
    explicit GenerateContextGuard(const Runtime* owner)
        : previous_owner_(g_generate_owner),
          previous_depth_(g_generate_depth) {
        g_generate_owner = owner;
        g_generate_depth = previous_depth_ + 1;
    }

    ~GenerateContextGuard() {
        g_generate_owner = previous_owner_;
        g_generate_depth = previous_depth_;
    }

    GenerateContextGuard(const GenerateContextGuard&) = delete;
    GenerateContextGuard& operator=(const GenerateContextGuard&) = delete;

private:
    const Runtime* previous_owner_;
    int previous_depth_;
};

} // namespace

Runtime::Runtime(std::unique_ptr<IInferenceEngine> engine)
    : engine_(std::move(engine)) {}

Runtime::~Runtime() { shutdown(); }

Status Runtime::load_model(const ModelDescriptor& model) {
    if (model.id.empty() || model.local_path.empty())
        return {ErrorCode::InvalidArgument, "Model id and local_path are required"};

    std::unique_lock<std::mutex> lock(mutex_);
    if (!engine_) return {ErrorCode::Internal, "Inference engine is not configured"};
    if (shutdown_requested_ || state_ == RuntimeState::Stopping ||
        state_ == RuntimeState::Stopped)
        return {ErrorCode::Busy, "Runtime cannot load a model in the current state"};
    if (generation_active_ || state_ == RuntimeState::Busy)
        return {ErrorCode::Busy, "Generation is active"};
    if (lifecycle_op_active_)
        return {ErrorCode::Busy, "Another model operation is active"};
    if (engine_model_loaded_ || state_ == RuntimeState::ModelLoaded)
        return {ErrorCode::Busy, "A model is already loaded"};

    lifecycle_op_active_ = true;
    IInferenceEngine* engine = engine_.get();
    lock.unlock();

    Status result;
    try {
        result = engine->load_model(model);
    } catch (...) {
        result = {ErrorCode::Internal, "Inference engine threw during model load"};
    }

    lock.lock();
    lifecycle_op_active_ = false;
    if (result.ok()) {
        engine_model_loaded_ = true;
        loaded_model_id_ = model.id;
    } else {
        engine_model_loaded_ = false;
        loaded_model_id_.clear();
    }
    if (shutdown_requested_)
        state_ = RuntimeState::Stopping;
    else
        state_ = result.ok() ? RuntimeState::ModelLoaded : RuntimeState::Error;
    cv_.notify_all();
    return result;
}

Status Runtime::unload_model() {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!engine_) return {ErrorCode::Internal, "Inference engine is not configured"};
    if (shutdown_requested_ || state_ == RuntimeState::Stopping ||
        state_ == RuntimeState::Stopped)
        return {ErrorCode::Busy, "Runtime is stopping or stopped"};
    if (generation_active_ || state_ == RuntimeState::Busy)
        return {ErrorCode::Busy, "Generation is active"};
    if (lifecycle_op_active_)
        return {ErrorCode::Busy, "Another model operation is active"};
    if (!engine_model_loaded_ ||
        (state_ != RuntimeState::ModelLoaded && state_ != RuntimeState::Error))
        return {ErrorCode::NotFound, "No model is loaded"};

    lifecycle_op_active_ = true;
    IInferenceEngine* engine = engine_.get();
    lock.unlock();

    Status result;
    try {
        result = engine->unload_model();
    } catch (...) {
        result = {ErrorCode::Internal, "Inference engine threw during model unload"};
    }

    lock.lock();
    lifecycle_op_active_ = false;
    if (result.ok()) {
        engine_model_loaded_ = false;
        loaded_model_id_.clear();
    }
    if (shutdown_requested_)
        state_ = RuntimeState::Stopping;
    else
        state_ = result.ok() ? RuntimeState::Ready : RuntimeState::Error;
    cv_.notify_all();
    return result;
}

Status Runtime::generate(const GenerationRequest& request, const TokenCallback& on_delta) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!engine_) return {ErrorCode::Internal, "Inference engine is not configured"};
    if (shutdown_requested_ || state_ == RuntimeState::Stopping ||
        state_ == RuntimeState::Stopped)
        return {ErrorCode::Busy, "Runtime is stopping or stopped"};
    if (generation_active_ || state_ == RuntimeState::Busy)
        return {ErrorCode::Busy, "Runtime is already generating"};
    if (lifecycle_op_active_)
        return {ErrorCode::Busy, "A model operation is active"};
    if (!engine_model_loaded_ || state_ != RuntimeState::ModelLoaded)
        return {ErrorCode::NotFound, "No model is loaded"};
    if (request.request_id.empty() || request.model_id.empty() || request.messages.empty())
        return {ErrorCode::InvalidArgument, "request_id, model_id and messages are required"};
    if (request.model_id != loaded_model_id_)
        return {ErrorCode::NotFound, "Requested model is not loaded"};

    generation_active_ = true;
    active_request_id_ = request.request_id;
    state_ = RuntimeState::Busy;
    IInferenceEngine* engine = engine_.get();
    lock.unlock();

    Status result;
    {
        GenerateContextGuard guard(this);
        try {
            result = engine->generate(request, on_delta);
        } catch (...) {
            result = {ErrorCode::Internal, "Inference engine threw during generation"};
        }
    }

    lock.lock();
    generation_active_ = false;
    active_request_id_.clear();
    if (shutdown_requested_) {
        if (!teardown_claimed_) {
            teardown_claimed_ = true;
            bool need_unload = engine_model_loaded_;
            lock.unlock();
            if (need_unload) {
                try {
                    engine->unload_model();
                } catch (...) {
                }
            }
            lock.lock();
            engine_model_loaded_ = false;
            loaded_model_id_.clear();
            state_ = RuntimeState::Stopped;
            cv_.notify_all();
            return result;
        }
        state_ = RuntimeState::Stopping;
        cv_.notify_all();
        return result;
    }
    state_ = RuntimeState::ModelLoaded;
    cv_.notify_all();
    return result;
}

void Runtime::cancel(const std::string& request_id) noexcept {
    IInferenceEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!engine_ || !generation_active_ || request_id != active_request_id_) return;
        engine = engine_.get();
    }
    try {
        engine->cancel(request_id);
    } catch (...) {
    }
}

void Runtime::shutdown() noexcept {
    const bool inside_callback =
        (g_generate_owner == this && g_generate_depth > 0);

    std::unique_lock<std::mutex> lock(mutex_);
    if (state_ == RuntimeState::Stopped) return;

    const bool already_requested = shutdown_requested_;
    shutdown_requested_ = true;
    if (!already_requested) state_ = RuntimeState::Stopping;

    std::string cancel_id;
    if (generation_active_) cancel_id = active_request_id_;
    IInferenceEngine* engine = engine_.get();
    lock.unlock();

    if (engine && !cancel_id.empty()) {
        try {
            engine->cancel(cancel_id);
        } catch (...) {
        }
    }

    if (inside_callback) return;

    lock.lock();
    cv_.wait(lock, [this] {
        return state_ == RuntimeState::Stopped ||
               (!teardown_claimed_ && !generation_active_ && !lifecycle_op_active_);
    });
    if (state_ == RuntimeState::Stopped) return;

    teardown_claimed_ = true;
    bool need_unload = engine_model_loaded_;
    engine = engine_.get();
    lock.unlock();

    if (engine && need_unload) {
        try {
            engine->unload_model();
        } catch (...) {
        }
    }

    lock.lock();
    engine_model_loaded_ = false;
    loaded_model_id_.clear();
    state_ = RuntimeState::Stopped;
    cv_.notify_all();
}

RuntimeState Runtime::state() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_;
}

} // namespace edgemind

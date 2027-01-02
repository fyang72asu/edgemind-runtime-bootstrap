#include "edgemind/llama_cpp_engine.h"

#include <llama.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#ifdef EDGEMIND_LLAMA_CPP_TEST_HOOKS
#include "llama_cpp_engine_test_hooks.h"
#endif

namespace edgemind {

#ifdef EDGEMIND_LLAMA_CPP_TEST_HOOKS
namespace llama_cpp_test {

namespace {
LoadStageHook g_load_stage_hook = nullptr;
ResourceReleaseHook g_resource_release_hook = nullptr;
bool g_synthetic_resources = false;
alignas(64) unsigned char g_synthetic_model_storage[64];
alignas(64) unsigned char g_synthetic_context_storage[64];
alignas(64) unsigned char g_synthetic_sampler_storage[64];
} // namespace

void set_load_stage_hook(LoadStageHook hook) { g_load_stage_hook = hook; }
void set_resource_release_hook(ResourceReleaseHook hook) {
    g_resource_release_hook = hook;
}
void set_use_synthetic_resources(bool enabled) {
    g_synthetic_resources = enabled;
}

bool use_synthetic_resources() { return g_synthetic_resources; }

llama_model* synthetic_model() {
    return reinterpret_cast<llama_model*>(g_synthetic_model_storage);
}
llama_context* synthetic_context() {
    return reinterpret_cast<llama_context*>(g_synthetic_context_storage);
}
llama_sampler* synthetic_sampler() {
    return reinterpret_cast<llama_sampler*>(g_synthetic_sampler_storage);
}

bool is_synthetic_model(const llama_model* model) {
    return reinterpret_cast<const void*>(model) ==
           reinterpret_cast<const void*>(g_synthetic_model_storage);
}
bool is_synthetic_context(const llama_context* context) {
    return reinterpret_cast<const void*>(context) ==
           reinterpret_cast<const void*>(g_synthetic_context_storage);
}
bool is_synthetic_sampler(const llama_sampler* sampler) {
    return reinterpret_cast<const void*>(sampler) ==
           reinterpret_cast<const void*>(g_synthetic_sampler_storage);
}

void notify_load_stage(LoadStage stage) {
    if (g_load_stage_hook) g_load_stage_hook(stage);
}
void notify_resource_release(const char* resource_name) {
    if (g_resource_release_hook) g_resource_release_hook(resource_name);
}

} // namespace llama_cpp_test
#endif

namespace {

constexpr uint32_t kMaxContextTokens = 2048;

struct LlamaModelDeleter {
    void operator()(llama_model* model) const noexcept {
        if (!model) return;
#ifdef EDGEMIND_LLAMA_CPP_TEST_HOOKS
        llama_cpp_test::notify_resource_release("model");
        if (llama_cpp_test::is_synthetic_model(model)) return;
#endif
        llama_model_free(model);
    }
};

struct LlamaContextDeleter {
    void operator()(llama_context* context) const noexcept {
        if (!context) return;
#ifdef EDGEMIND_LLAMA_CPP_TEST_HOOKS
        llama_cpp_test::notify_resource_release("context");
        if (llama_cpp_test::is_synthetic_context(context)) return;
#endif
        llama_free(context);
    }
};

struct LlamaSamplerDeleter {
    void operator()(llama_sampler* sampler) const noexcept {
        if (!sampler) return;
#ifdef EDGEMIND_LLAMA_CPP_TEST_HOOKS
        llama_cpp_test::notify_resource_release("sampler");
        if (llama_cpp_test::is_synthetic_sampler(sampler)) return;
#endif
        llama_sampler_free(sampler);
    }
};

struct LlamaBatchDeleter {
    void operator()(llama_batch_ext* batch) const noexcept {
        if (batch) llama_batch_ext_free(batch);
    }
};

using LlamaModelPtr = std::unique_ptr<llama_model, LlamaModelDeleter>;
using LlamaContextPtr = std::unique_ptr<llama_context, LlamaContextDeleter>;
using LlamaSamplerPtr = std::unique_ptr<llama_sampler, LlamaSamplerDeleter>;
using LlamaBatchPtr = std::unique_ptr<llama_batch_ext, LlamaBatchDeleter>;

void ensure_backend_initialized() {
    static std::once_flag init_flag;
    std::call_once(init_flag, [] { llama_backend_init(); });
}

bool abort_callback(void* data) {
    auto* flag = static_cast<std::atomic<bool>*>(data);
    return flag && flag->load(std::memory_order_acquire);
}

bool can_open_model_file(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) return false;
    char probe = 0;
    file.read(&probe, 1);
    return file.gcount() > 0;
}

bool add_to_sampler_chain(llama_sampler* chain, llama_sampler* sampler) {
    if (!sampler) return false;
    llama_sampler_chain_add(chain, sampler);
    return true;
}

LlamaSamplerPtr make_greedy_sampler() {
    auto params = llama_sampler_chain_default_params();
    params.no_perf = true;
    LlamaSamplerPtr chain(llama_sampler_chain_init(params));
    if (!chain) return nullptr;
    if (!add_to_sampler_chain(chain.get(), llama_sampler_init_greedy())) {
        return nullptr;
    }
    return chain;
}

LlamaSamplerPtr make_sampler(const GenerationOptions& options) {
    if (options.temperature <= 0.0) {
        return make_greedy_sampler();
    }
    auto params = llama_sampler_chain_default_params();
    params.no_perf = true;
    LlamaSamplerPtr chain(llama_sampler_chain_init(params));
    if (!chain) return nullptr;
    if (!add_to_sampler_chain(chain.get(), llama_sampler_init_top_k(40)) ||
        !add_to_sampler_chain(chain.get(), llama_sampler_init_top_p(
                                            static_cast<float>(options.top_p), 1)) ||
        !add_to_sampler_chain(chain.get(), llama_sampler_init_temp(
                                            static_cast<float>(options.temperature))) ||
        !add_to_sampler_chain(chain.get(),
                              llama_sampler_init_dist(LLAMA_DEFAULT_SEED))) {
        return nullptr;
    }
    return chain;
}

bool token_to_piece(const llama_vocab* vocab, llama_token token, std::string& out) {
    char buffer[256];
    int32_t length = llama_token_to_piece(vocab, token, buffer,
                                          static_cast<int32_t>(sizeof(buffer)), 0, true);
    if (length >= 0) {
        out.assign(buffer, static_cast<std::size_t>(length));
        return true;
    }
    if (length == std::numeric_limits<int32_t>::min()) return false;
    const std::size_t required = static_cast<std::size_t>(-length);
    std::string dynamic(required, '\0');
    int32_t written = llama_token_to_piece(vocab, token, &dynamic[0],
                                           static_cast<int32_t>(dynamic.size()), 0, true);
    if (written < 0) return false;
    dynamic.resize(static_cast<std::size_t>(written));
    out = std::move(dynamic);
    return true;
}

std::string build_prompt(const std::vector<ChatMessage>& messages) {
    std::string prompt;
    for (const auto& message : messages) {
        if (message.content.empty()) continue;
        if (!prompt.empty()) prompt.push_back('\n');
        prompt += message.content;
    }
    return prompt;
}

bool fill_batch_with_tokens(llama_batch_ext* batch, const llama_token* tokens,
                            int32_t count, llama_pos first_position) {
    if (!batch || !tokens || count <= 0) return false;
    llama_batch_ext_clear(batch);
    for (int32_t i = 0; i < count; ++i) {
        int32_t index = llama_batch_ext_add_token(batch, 0, tokens[i]);
        if (index < 0) return false;
        llama_pos position = first_position + i;
        if (!llama_batch_ext_set_pos(batch, index, &position)) return false;
    }
    return llama_batch_ext_set_output_logits(batch, count - 1, true);
}

} // namespace

class LlamaCppEngine::Impl {
public:
    std::mutex operation_mutex;
    std::mutex cancel_mutex;
    std::atomic<bool> cancel_requested{false};
    std::atomic<bool> loaded{false};
    bool generating = false;
    std::string active_request_id;
    std::string loaded_model_id;
    int n_ctx = 0;
    LlamaModelPtr model;
    LlamaContextPtr context;
};

LlamaCppEngine::LlamaCppEngine() : impl_(std::make_unique<Impl>()) {}

LlamaCppEngine::~LlamaCppEngine() = default;

Status LlamaCppEngine::load_model(const ModelDescriptor& model) {
    if (model.id.empty() || model.local_path.empty()) {
        return {ErrorCode::InvalidArgument, "Model id and local_path are required"};
    }
    if (!can_open_model_file(model.local_path)) {
        return {ErrorCode::InvalidArgument, "Model file does not exist or is not readable"};
    }

    std::lock_guard<std::mutex> operation_lock(impl_->operation_mutex);
    if (impl_->generating) {
        return {ErrorCode::Busy, "Generation is active"};
    }
    if (impl_->loaded.load(std::memory_order_acquire)) {
        return {ErrorCode::Busy, "A model is already loaded"};
    }

    try {
        ensure_backend_initialized();
#ifdef EDGEMIND_LLAMA_CPP_TEST_HOOKS
        llama_cpp_test::notify_load_stage(llama_cpp_test::LoadStage::BeforeModelLoad);
#endif

        auto model_params = llama_model_default_params();
        model_params.n_gpu_layers = 0;

        LlamaModelPtr loaded_model;
#ifdef EDGEMIND_LLAMA_CPP_TEST_HOOKS
        if (llama_cpp_test::use_synthetic_resources()) {
            loaded_model.reset(llama_cpp_test::synthetic_model());
        } else {
            loaded_model.reset(
                llama_model_load_from_file(model.local_path.c_str(), model_params));
        }
#else
        loaded_model.reset(llama_model_load_from_file(model.local_path.c_str(), model_params));
#endif
        if (!loaded_model) {
            return {ErrorCode::ModelLoadFailed, "Failed to load GGUF model"};
        }
#ifdef EDGEMIND_LLAMA_CPP_TEST_HOOKS
        llama_cpp_test::notify_load_stage(llama_cpp_test::LoadStage::AfterModelLoad);
#endif

        int32_t train_ctx = 0;
#ifdef EDGEMIND_LLAMA_CPP_TEST_HOOKS
        if (llama_cpp_test::use_synthetic_resources()) {
            train_ctx = static_cast<int32_t>(kMaxContextTokens);
        } else {
            train_ctx = llama_model_n_ctx_train(loaded_model.get());
        }
#else
        train_ctx = llama_model_n_ctx_train(loaded_model.get());
#endif
        if (train_ctx <= 0) train_ctx = static_cast<int32_t>(kMaxContextTokens);
        uint32_t n_ctx = std::min<uint32_t>(static_cast<uint32_t>(train_ctx), kMaxContextTokens);
        if (model.context_length > 0) {
            uint32_t requested = model.context_length > n_ctx
                                     ? n_ctx
                                     : static_cast<uint32_t>(model.context_length);
            if (requested >= 64) n_ctx = requested;
        }

        auto context_params = llama_context_default_params();
        context_params.n_ctx = n_ctx;
        context_params.n_batch = n_ctx;
        context_params.no_perf = true;
        context_params.embeddings = false;
        context_params.abort_callback = abort_callback;
        context_params.abort_callback_data = &impl_->cancel_requested;

        LlamaContextPtr context;
#ifdef EDGEMIND_LLAMA_CPP_TEST_HOOKS
        if (llama_cpp_test::use_synthetic_resources()) {
            context.reset(llama_cpp_test::synthetic_context());
        } else {
            context.reset(llama_init_from_model(loaded_model.get(), context_params));
        }
#else
        context.reset(llama_init_from_model(loaded_model.get(), context_params));
#endif
        if (!context) {
            return {ErrorCode::ModelLoadFailed, "Failed to initialize llama context"};
        }
#ifdef EDGEMIND_LLAMA_CPP_TEST_HOOKS
        llama_cpp_test::notify_load_stage(llama_cpp_test::LoadStage::AfterContextCreate);
#endif

        LlamaSamplerPtr probe_sampler;
#ifdef EDGEMIND_LLAMA_CPP_TEST_HOOKS
        if (llama_cpp_test::use_synthetic_resources()) {
            probe_sampler.reset(llama_cpp_test::synthetic_sampler());
        } else {
            probe_sampler = make_greedy_sampler();
        }
#else
        probe_sampler = make_greedy_sampler();
#endif
        if (!probe_sampler) {
            return {ErrorCode::ModelLoadFailed, "Failed to initialize llama sampler"};
        }
#ifdef EDGEMIND_LLAMA_CPP_TEST_HOOKS
        llama_cpp_test::notify_load_stage(llama_cpp_test::LoadStage::AfterSamplerProbe);
#endif

        std::string prepared_model_id = model.id;
#ifdef EDGEMIND_LLAMA_CPP_TEST_HOOKS
        llama_cpp_test::notify_load_stage(llama_cpp_test::LoadStage::BeforeCommit);
#endif

        {
            std::lock_guard<std::mutex> cancel_lock(impl_->cancel_mutex);
            impl_->cancel_requested.store(false, std::memory_order_release);
            impl_->active_request_id.clear();
            impl_->model = std::move(loaded_model);
            impl_->context = std::move(context);
            impl_->n_ctx = static_cast<int>(n_ctx);
            impl_->loaded_model_id.swap(prepared_model_id);
            impl_->loaded.store(true, std::memory_order_release);
        }
        return Status::success();
    } catch (const std::exception&) {
        return {ErrorCode::Internal, "Exception during llama.cpp model load"};
    } catch (...) {
        return {ErrorCode::Internal, "Unknown exception during llama.cpp model load"};
    }
}

Status LlamaCppEngine::unload_model() {
    std::lock_guard<std::mutex> operation_lock(impl_->operation_mutex);
    if (impl_->generating) {
        return {ErrorCode::Busy, "Generation is active"};
    }
    if (!impl_->loaded.load(std::memory_order_acquire)) {
        return {ErrorCode::NotFound, "No model is loaded"};
    }

    {
        std::lock_guard<std::mutex> cancel_lock(impl_->cancel_mutex);
        impl_->cancel_requested.store(false, std::memory_order_release);
        impl_->active_request_id.clear();
    }

    impl_->context.reset();
    impl_->model.reset();
    impl_->loaded_model_id.clear();
    impl_->n_ctx = 0;
    impl_->loaded.store(false, std::memory_order_release);
    return Status::success();
}

bool LlamaCppEngine::is_loaded() const noexcept {
    return impl_ && impl_->loaded.load(std::memory_order_acquire);
}

Status LlamaCppEngine::generate(const GenerationRequest& request,
                                const TokenCallback& on_delta) {
    std::unique_lock<std::mutex> operation_lock(impl_->operation_mutex);
    if (!impl_->loaded.load(std::memory_order_acquire) || !impl_->model || !impl_->context) {
        return {ErrorCode::NotFound, "No model is loaded"};
    }
    if (impl_->generating) {
        return {ErrorCode::Busy, "Engine is already generating"};
    }
    if (request.request_id.empty() || request.model_id.empty() || request.messages.empty()) {
        return {ErrorCode::InvalidArgument, "request_id, model_id and messages are required"};
    }
    if (request.model_id != impl_->loaded_model_id) {
        return {ErrorCode::NotFound, "Requested model is not loaded"};
    }
    if (request.options.max_tokens == 0) {
        return {ErrorCode::InvalidArgument, "max_tokens must be greater than zero"};
    }
    if (!std::isfinite(request.options.temperature) || request.options.temperature < 0.0) {
        return {ErrorCode::InvalidArgument, "temperature must be finite and non-negative"};
    }
    if (!std::isfinite(request.options.top_p) || request.options.top_p <= 0.0 ||
        request.options.top_p > 1.0) {
        return {ErrorCode::InvalidArgument, "top_p must be in (0, 1]"};
    }

    std::string request_id_copy;
    try {
        request_id_copy = request.request_id;
    } catch (...) {
        return {ErrorCode::Internal, "Exception preparing generation state"};
    }

    impl_->generating = true;
    {
        std::lock_guard<std::mutex> cancel_lock(impl_->cancel_mutex);
        impl_->cancel_requested.store(false, std::memory_order_release);
        impl_->active_request_id.swap(request_id_copy);
    }
    struct GenerationReset {
        std::mutex* cancel_mutex;
        std::string* active_request_id;
        std::mutex* operation_mutex;
        bool* generating;
        ~GenerationReset() {
            std::lock_guard<std::mutex> operation_lock_inner(*operation_mutex);
            {
                std::lock_guard<std::mutex> cancel_lock(*cancel_mutex);
                active_request_id->clear();
            }
            *generating = false;
        }
    } generation_reset{&impl_->cancel_mutex, &impl_->active_request_id,
                       &impl_->operation_mutex, &impl_->generating};

    operation_lock.unlock();

    try {
        const llama_vocab* vocab = llama_model_get_vocab(impl_->model.get());
        if (!vocab) {
            return {ErrorCode::Internal, "Model vocabulary is unavailable"};
        }

        std::string prompt = build_prompt(request.messages);
        if (prompt.empty()) {
            return {ErrorCode::InvalidArgument, "Prompt content is empty"};
        }

        int32_t prompt_tokens = -llama_tokenize(
            vocab, prompt.c_str(), static_cast<int32_t>(prompt.size()), nullptr, 0, true, true);
        if (prompt_tokens <= 0) {
            return {ErrorCode::InvalidArgument, "Prompt tokenization failed"};
        }
        if (prompt_tokens >= impl_->n_ctx) {
            return {ErrorCode::InvalidArgument, "Prompt exceeds model context window"};
        }
        if (static_cast<int64_t>(prompt_tokens) +
                static_cast<int64_t>(request.options.max_tokens) >
            impl_->n_ctx) {
            return {ErrorCode::InvalidArgument, "Prompt and max_tokens exceed model context window"};
        }

        std::vector<llama_token> tokens(static_cast<std::size_t>(prompt_tokens));
        int32_t tokenized = llama_tokenize(
            vocab, prompt.c_str(), static_cast<int32_t>(prompt.size()), tokens.data(),
            static_cast<int32_t>(tokens.size()), true, true);
        if (tokenized < 0) {
            return {ErrorCode::InvalidArgument, "Failed to tokenize prompt"};
        }
        tokens.resize(static_cast<std::size_t>(tokenized));
        if (tokens.empty()) {
            return {ErrorCode::InvalidArgument, "Prompt produced no tokens"};
        }

        llama_memory_clear(llama_get_memory(impl_->context.get()), true);

        LlamaBatchPtr batch(llama_batch_ext_init(impl_->context.get()));
        if (!batch) {
            return {ErrorCode::InferenceFailed, "Failed to allocate llama batch"};
        }

        LlamaSamplerPtr sampler = make_sampler(request.options);
        if (!sampler) {
            return {ErrorCode::InferenceFailed, "Failed to create llama sampler"};
        }

        if (!fill_batch_with_tokens(batch.get(), tokens.data(),
                                    static_cast<int32_t>(tokens.size()), 0)) {
            return {ErrorCode::InferenceFailed, "Failed to prepare prompt batch"};
        }

        const int32_t max_tokens = static_cast<int32_t>(request.options.max_tokens);
        int32_t generated = 0;
        while (generated < max_tokens) {
            if (impl_->cancel_requested.load(std::memory_order_acquire)) {
                return {ErrorCode::Cancelled, "Generation cancelled"};
            }

            int32_t processed = llama_process(
                impl_->context.get(), LLAMA_PROCESS_TYPE_DECODE, batch.get());
            if (processed != 0) {
                if (impl_->cancel_requested.load(std::memory_order_acquire)) {
                    return {ErrorCode::Cancelled, "Generation cancelled"};
                }
                return {ErrorCode::InferenceFailed, "llama.cpp decode failed"};
            }

            if (impl_->cancel_requested.load(std::memory_order_acquire)) {
                return {ErrorCode::Cancelled, "Generation cancelled"};
            }

            llama_token sampled = llama_sampler_sample(sampler.get(), impl_->context.get(), -1);
            if (sampled == LLAMA_TOKEN_NULL) {
                return {ErrorCode::InferenceFailed, "Sampler returned an invalid token"};
            }
            if (llama_vocab_is_eog(vocab, sampled)) {
                break;
            }

            std::string piece;
            if (!token_to_piece(vocab, sampled, piece)) {
                return {ErrorCode::InferenceFailed, "Failed to convert token to text"};
            }
            if (!piece.empty() && on_delta) {
                try {
                    on_delta(piece);
                } catch (...) {
                    return {ErrorCode::Internal, "Token callback threw an exception"};
                }
            }

            ++generated;
            if (generated >= max_tokens) break;
            if (impl_->cancel_requested.load(std::memory_order_acquire)) {
                return {ErrorCode::Cancelled, "Generation cancelled"};
            }

            const llama_pos position = static_cast<llama_pos>(tokens.size()) + generated - 1;
            if (!fill_batch_with_tokens(batch.get(), &sampled, 1, position)) {
                return {ErrorCode::InferenceFailed, "Failed to prepare generation batch"};
            }
        }

        return Status::success();
    } catch (const std::exception&) {
        return {ErrorCode::Internal, "Exception during llama.cpp generation"};
    } catch (...) {
        return {ErrorCode::Internal, "Unknown exception during llama.cpp generation"};
    }
}

void LlamaCppEngine::cancel(const std::string& request_id) noexcept {
    if (!impl_) return;
    try {
        std::lock_guard<std::mutex> cancel_lock(impl_->cancel_mutex);
        if (!impl_->active_request_id.empty() &&
            request_id == impl_->active_request_id) {
            impl_->cancel_requested.store(true, std::memory_order_release);
        }
    } catch (...) {
    }
}

} // namespace edgemind

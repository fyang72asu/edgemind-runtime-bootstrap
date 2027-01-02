#include "edgemind/llama_cpp_engine.h"
#include "edgemind/runtime.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

using namespace edgemind;

namespace {

constexpr const char* kModelId = "local-gguf-model";

GenerationRequest make_request(const std::string& request_id, std::uint32_t max_tokens) {
    GenerationRequest request;
    request.request_id = request_id;
    request.model_id = kModelId;
    request.messages.push_back({"user", "Once upon a time"});
    request.options.max_tokens = max_tokens;
    request.options.temperature = 0.0;
    request.options.top_p = 0.9;
    return request;
}

std::string resolve_model_path(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--model" && i + 1 < argc) return argv[i + 1];
    }
    const char* env_path = std::getenv("EDGEMIND_TEST_MODEL_PATH");
    if (env_path && env_path[0] != '\0') return env_path;
    return std::string();
}

int report_failure(const char* step, const Status& status) {
    std::fprintf(stderr, "%s failed: code=%d message=[%s]\n", step,
                 static_cast<int>(status.code), status.message.c_str());
    return 1;
}

int report_state_failure(const char* step, RuntimeState expected, RuntimeState actual) {
    std::fprintf(stderr, "%s: expected runtime state %d but got %d\n", step,
                 static_cast<int>(expected), static_cast<int>(actual));
    return 1;
}

} // namespace

int main(int argc, char** argv) {
    const std::string model_path = resolve_model_path(argc, argv);
    if (model_path.empty()) {
        std::fprintf(stderr,
                     "Missing model path. Set EDGEMIND_TEST_MODEL_PATH or pass "
                     "--model <path-to-gguf>.\n");
        return 2;
    }

    ModelDescriptor model;
    model.id = kModelId;
    model.display_name = "Day 4 local GGUF example";
    model.format = "gguf";
    model.local_path = model_path;

    auto engine = std::make_unique<LlamaCppEngine>();
    LlamaCppEngine* engine_handle = engine.get();
    Runtime runtime(std::move(engine));

    if (runtime.state() != RuntimeState::Created) {
        return report_state_failure("initial state", RuntimeState::Created, runtime.state());
    }
    std::printf("initial state=%d\n", static_cast<int>(runtime.state()));

    Status loaded = runtime.load_model(model);
    if (!loaded.ok()) return report_failure("load_model", loaded);
    if (runtime.state() != RuntimeState::ModelLoaded) {
        return report_state_failure("after load_model", RuntimeState::ModelLoaded,
                                    runtime.state());
    }
    std::printf("loaded state=%d engine_is_loaded=%d\n",
                static_cast<int>(runtime.state()), engine_handle->is_loaded() ? 1 : 0);

    std::string first_output;
    std::size_t first_chunks = 0;
    bool first_generate_returned = false;
    bool late_callback_seen = false;
    Status first = runtime.generate(
        make_request("day4-req-1", 16), [&](const std::string& delta) {
            if (first_generate_returned) late_callback_seen = true;
            ++first_chunks;
            first_output += delta;
            std::fwrite(delta.data(), 1, delta.size(), stdout);
            std::fflush(stdout);
        });
    first_generate_returned = true;
    std::printf("\n");
    if (late_callback_seen) {
        std::fprintf(stderr, "callback invoked after generate returned\n");
        return 1;
    }
    if (!first.ok()) return report_failure("generate#1", first);
    if (first_chunks == 0 || first_output.empty()) {
        std::fprintf(stderr, "generate#1 produced no streamed output\n");
        return 1;
    }
    std::printf("generate#1 ok chunks=%zu state=%d\n", first_chunks,
                static_cast<int>(runtime.state()));

    std::mutex sync_mutex;
    std::condition_variable sync_cv;
    bool cancel_token_seen = false;
    bool cancel_issued = false;
    std::string cancel_output;
    std::thread canceller([&] {
        {
            std::unique_lock<std::mutex> lock(sync_mutex);
            sync_cv.wait_for(lock, std::chrono::seconds(10),
                             [&] { return cancel_token_seen; });
        }
        runtime.cancel("day4-req-cancel");
        {
            std::lock_guard<std::mutex> lock(sync_mutex);
            cancel_issued = true;
        }
        sync_cv.notify_all();
    });

    Status cancelled = runtime.generate(
        make_request("day4-req-cancel", 128), [&](const std::string& delta) {
            cancel_output += delta;
            std::unique_lock<std::mutex> lock(sync_mutex);
            if (!cancel_token_seen) {
                cancel_token_seen = true;
                sync_cv.notify_all();
                sync_cv.wait_for(lock, std::chrono::seconds(10),
                                 [&] { return cancel_issued; });
            }
        });
    canceller.join();
    if (cancelled.code != ErrorCode::Cancelled) {
        return report_failure("cancelled generate", cancelled);
    }
    if (runtime.state() != RuntimeState::ModelLoaded) {
        return report_state_failure("after cancel", RuntimeState::ModelLoaded,
                                    runtime.state());
    }
    std::printf("cancelled status=%d output=[%s] state=%d\n",
                static_cast<int>(cancelled.code), cancel_output.c_str(),
                static_cast<int>(runtime.state()));

    std::string after_cancel_output;
    Status after_cancel = runtime.generate(
        make_request("day4-req-2", 8),
        [&](const std::string& delta) { after_cancel_output += delta; });
    if (!after_cancel.ok()) return report_failure("generate#2 after cancel", after_cancel);
    if (after_cancel_output.empty()) {
        std::fprintf(stderr, "generate#2 produced no output\n");
        return 1;
    }
    std::printf("generate#2 ok output=[%s] state=%d\n", after_cancel_output.c_str(),
                static_cast<int>(runtime.state()));

    Status unloaded = runtime.unload_model();
    if (!unloaded.ok()) return report_failure("unload_model", unloaded);
    if (runtime.state() != RuntimeState::Ready || engine_handle->is_loaded()) {
        return report_state_failure("after unload_model", RuntimeState::Ready,
                                    runtime.state());
    }
    std::printf("unloaded state=%d engine_is_loaded=%d\n",
                static_cast<int>(runtime.state()), engine_handle->is_loaded() ? 1 : 0);

    Status reloaded = runtime.load_model(model);
    if (!reloaded.ok()) return report_failure("reload_model", reloaded);
    if (runtime.state() != RuntimeState::ModelLoaded || !engine_handle->is_loaded()) {
        return report_state_failure("after reload_model", RuntimeState::ModelLoaded,
                                    runtime.state());
    }
    std::printf("reloaded state=%d engine_is_loaded=%d\n",
                static_cast<int>(runtime.state()), engine_handle->is_loaded() ? 1 : 0);

    std::string reloaded_output;
    Status after_reload = runtime.generate(
        make_request("day4-req-3", 8),
        [&](const std::string& delta) { reloaded_output += delta; });
    if (!after_reload.ok()) return report_failure("generate#3 after reload", after_reload);
    if (reloaded_output.empty()) {
        std::fprintf(stderr, "generate#3 produced no output\n");
        return 1;
    }
    std::printf("generate#3 ok output=[%s] state=%d\n", reloaded_output.c_str(),
                static_cast<int>(runtime.state()));

    const std::size_t chunks_before_shutdown = first_chunks;
    runtime.shutdown();
    if (runtime.state() != RuntimeState::Stopped) {
        return report_state_failure("after shutdown", RuntimeState::Stopped, runtime.state());
    }
    if (engine_handle->is_loaded()) {
        std::fprintf(stderr, "engine still reports loaded after shutdown\n");
        return 1;
    }
    if (first_chunks != chunks_before_shutdown) {
        std::fprintf(stderr, "callback invoked after shutdown\n");
        return 1;
    }
    runtime.shutdown();
    std::printf("shutdown state=%d engine_is_loaded=%d repeated_shutdown_state=%d\n",
                static_cast<int>(runtime.state()), engine_handle->is_loaded() ? 1 : 0,
                static_cast<int>(runtime.state()));
    std::printf("day4 local runtime example: all steps passed\n");
    return 0;
}

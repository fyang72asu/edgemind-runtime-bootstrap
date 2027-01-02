#include "edgemind/llama_cpp_engine.h"
#include "edgemind/runtime.h"
#include "test_check.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

using namespace edgemind;

namespace {

constexpr const char* kModelId = "day4-model";

std::string make_temp_path(const std::string& tag) {
    return "/tmp/edgemind_day4_" + tag + "_" +
           std::to_string(static_cast<long long>(
               std::chrono::steady_clock::now().time_since_epoch().count())) +
           ".gguf";
}

ModelDescriptor make_descriptor(const std::string& id, const std::string& path) {
    ModelDescriptor model;
    model.id = id;
    model.local_path = path;
    model.format = "gguf";
    return model;
}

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

void test_runtime_full_workflow(const std::string& model_path) {
    auto engine = std::make_unique<LlamaCppEngine>();
    LlamaCppEngine* engine_handle = engine.get();
    Runtime runtime(std::move(engine));

    CHECK(runtime.state() == RuntimeState::Created);
    CHECK(!engine_handle->is_loaded());

    const ModelDescriptor model = make_descriptor(kModelId, model_path);
    CHECK(runtime.load_model(model).ok());
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
    CHECK(engine_handle->is_loaded());

    std::string first_output;
    std::size_t first_chunks = 0;
    bool first_returned = false;
    bool late_callback = false;
    Status first = runtime.generate(
        make_request("day4-req-1", 16), [&](const std::string& delta) {
            if (first_returned) late_callback = true;
            ++first_chunks;
            first_output += delta;
        });
    first_returned = true;
    CHECK(!late_callback);
    CHECK(first.ok());
    CHECK(first_chunks > 0);
    CHECK(!first_output.empty());
    CHECK(runtime.state() == RuntimeState::ModelLoaded);

    Status callback_threw = runtime.generate(
        make_request("day4-req-callback-throw", 8),
        [](const std::string&) { throw std::runtime_error("injected callback exception"); });
    CHECK(callback_threw.code == ErrorCode::Internal);
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
    CHECK(engine_handle->is_loaded());

    std::mutex sync_mutex;
    std::condition_variable sync_cv;
    bool first_token_seen = false;
    bool cancel_done = false;
    std::string cancel_output;
    std::thread canceller([&] {
        {
            std::unique_lock<std::mutex> lock(sync_mutex);
            sync_cv.wait_for(lock, std::chrono::seconds(10),
                             [&] { return first_token_seen; });
        }
        runtime.cancel("day4-req-cancel");
        {
            std::lock_guard<std::mutex> lock(sync_mutex);
            cancel_done = true;
        }
        sync_cv.notify_all();
    });

    Status cancelled = runtime.generate(
        make_request("day4-req-cancel", 128), [&](const std::string& delta) {
            cancel_output += delta;
            std::unique_lock<std::mutex> lock(sync_mutex);
            if (!first_token_seen) {
                first_token_seen = true;
                sync_cv.notify_all();
                sync_cv.wait_for(lock, std::chrono::seconds(10),
                                 [&] { return cancel_done; });
            }
        });
    canceller.join();
    std::printf("day4 runtime cancel status=%d tokens_before_cancel=[%s]\n",
                static_cast<int>(cancelled.code), cancel_output.c_str());
    CHECK(first_token_seen);
    CHECK(cancelled.code == ErrorCode::Cancelled);
    CHECK(runtime.state() == RuntimeState::ModelLoaded);

    std::string after_cancel_output;
    Status after_cancel = runtime.generate(
        make_request("day4-req-2", 8),
        [&](const std::string& delta) { after_cancel_output += delta; });
    CHECK(after_cancel.ok());
    CHECK(!after_cancel_output.empty());
    CHECK(runtime.state() == RuntimeState::ModelLoaded);

    CHECK(runtime.unload_model().ok());
    CHECK(runtime.state() == RuntimeState::Ready);
    CHECK(!engine_handle->is_loaded());
    CHECK(runtime.unload_model().code == ErrorCode::NotFound);

    CHECK(runtime.load_model(model).ok());
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
    CHECK(engine_handle->is_loaded());

    std::string reloaded_output;
    Status after_reload = runtime.generate(
        make_request("day4-req-3", 8),
        [&](const std::string& delta) { reloaded_output += delta; });
    CHECK(after_reload.ok());
    CHECK(!reloaded_output.empty());
    CHECK(runtime.state() == RuntimeState::ModelLoaded);

    const std::size_t chunks_before_shutdown = first_chunks;
    runtime.shutdown();
    CHECK(runtime.state() == RuntimeState::Stopped);
    CHECK(!engine_handle->is_loaded());
    CHECK(first_chunks == chunks_before_shutdown);
    runtime.shutdown();
    CHECK(runtime.state() == RuntimeState::Stopped);
    CHECK(!engine_handle->is_loaded());
    CHECK(runtime.generate(make_request("after-shutdown", 4),
                           [](const std::string&) {})
              .code == ErrorCode::Busy);
}

void test_runtime_load_failure_cases(const std::string& model_path) {
    auto engine = std::make_unique<LlamaCppEngine>();
    LlamaCppEngine* engine_handle = engine.get();
    Runtime runtime(std::move(engine));

    CHECK(runtime.unload_model().code == ErrorCode::NotFound);

    const std::string missing_path = make_temp_path("missing");
    std::remove(missing_path.c_str());
    Status missing = runtime.load_model(make_descriptor(kModelId, missing_path));
    CHECK(missing.code == ErrorCode::InvalidArgument);
    CHECK(runtime.state() == RuntimeState::Error);
    CHECK(!engine_handle->is_loaded());
    CHECK(runtime.unload_model().code == ErrorCode::NotFound);

    const ModelDescriptor valid_model = make_descriptor(kModelId, model_path);
    CHECK(runtime.load_model(valid_model).ok());
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
    CHECK(engine_handle->is_loaded());
    CHECK(runtime.unload_model().ok());
    CHECK(runtime.state() == RuntimeState::Ready);

    const std::string invalid_path = make_temp_path("invalid");
    {
        std::ofstream file(invalid_path, std::ios::binary);
        CHECK(file.is_open());
        file << "this is not a valid gguf file";
    }
    Status invalid = runtime.load_model(make_descriptor("bad-model", invalid_path));
    CHECK(invalid.code == ErrorCode::ModelLoadFailed);
    CHECK(runtime.state() == RuntimeState::Error);
    CHECK(!engine_handle->is_loaded());
    CHECK(runtime.unload_model().code == ErrorCode::NotFound);
    std::remove(invalid_path.c_str());

    CHECK(runtime.load_model(valid_model).ok());
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
    CHECK(engine_handle->is_loaded());

    runtime.shutdown();
    CHECK(runtime.state() == RuntimeState::Stopped);
    CHECK(!engine_handle->is_loaded());
}

} // namespace

int main() {
    const char* model_path = std::getenv("EDGEMIND_TEST_MODEL_PATH");
    if (!model_path || model_path[0] == '\0') {
        std::printf("SKIPPED: EDGEMIND_TEST_MODEL_PATH is not set\n");
        return 77;
    }
    std::ifstream probe(model_path, std::ios::binary);
    if (!probe.good()) {
        std::printf("SKIPPED: model file not readable: %s\n", model_path);
        return 77;
    }
    probe.close();

    test_runtime_full_workflow(model_path);
    test_runtime_load_failure_cases(model_path);
    return edgemind_test::finish("day4_macos_local_runtime_integration_test");
}

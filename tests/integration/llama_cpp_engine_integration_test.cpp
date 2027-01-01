#include "edgemind/llama_cpp_engine.h"
#include "edgemind/runtime.h"
#include "test_check.h"
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>

using namespace edgemind;

namespace {

GenerationRequest make_request(const std::string& request_id, std::uint32_t max_tokens) {
    GenerationRequest request;
    request.request_id = request_id;
    request.model_id = "stories260K";
    request.messages.push_back({"user", "Once upon a time"});
    request.options.max_tokens = max_tokens;
    request.options.temperature = 0.0;
    request.options.top_p = 0.9;
    return request;
}

void test_real_model_inference(const std::string& model_path) {
    LlamaCppEngine engine;
    ModelDescriptor model;
    model.id = "stories260K";
    model.local_path = model_path;
    model.format = "gguf";

    CHECK(engine.load_model(model).ok());
    CHECK(engine.is_loaded());

    std::string first_output;
    auto first = engine.generate(make_request("req-1", 16),
                                 [&](const std::string& delta) { first_output += delta; });
    std::printf("generate#1 status=%d message=[%s] output=[%s]\n",
                static_cast<int>(first.code), first.message.c_str(), first_output.c_str());
    CHECK(first.ok());
    CHECK(!first_output.empty());

    std::mutex sync_mutex;
    std::condition_variable sync_cv;
    bool first_token_seen = false;
    bool cancel_issued = false;
    std::string cancel_output;

    std::thread canceller([&] {
        {
            std::unique_lock<std::mutex> lock(sync_mutex);
            sync_cv.wait_for(lock, std::chrono::seconds(10), [&] { return first_token_seen; });
        }
        engine.cancel("req-cancel");
        {
            std::lock_guard<std::mutex> lock(sync_mutex);
            cancel_issued = true;
        }
        sync_cv.notify_all();
    });

    auto cancelled = engine.generate(
        make_request("req-cancel", 128), [&](const std::string& delta) {
            cancel_output += delta;
            std::unique_lock<std::mutex> lock(sync_mutex);
            if (!first_token_seen) {
                first_token_seen = true;
                sync_cv.notify_all();
                sync_cv.wait_for(lock, std::chrono::seconds(10), [&] { return cancel_issued; });
            }
        });
    canceller.join();

    std::printf("cancel status=%d message=[%s] tokens_before_cancel=[%s]\n",
                static_cast<int>(cancelled.code), cancelled.message.c_str(),
                cancel_output.c_str());
    CHECK(first_token_seen);
    CHECK(cancelled.code == ErrorCode::Cancelled);

    std::string after_cancel_output;
    auto after_cancel = engine.generate(
        make_request("req-2", 8), [&](const std::string& delta) { after_cancel_output += delta; });
    std::printf("generate#2-after-cancel status=%d output=[%s]\n",
                static_cast<int>(after_cancel.code), after_cancel_output.c_str());
    CHECK(after_cancel.ok());
    CHECK(!after_cancel_output.empty());

    CHECK(engine.unload_model().ok());
    CHECK(!engine.is_loaded());
    CHECK(engine.unload_model().code == ErrorCode::NotFound);

    CHECK(engine.load_model(model).ok());
    CHECK(engine.is_loaded());

    std::string reloaded_output;
    auto reloaded = engine.generate(
        make_request("req-3", 8), [&](const std::string& delta) { reloaded_output += delta; });
    std::printf("generate#3-after-reload status=%d output=[%s]\n",
                static_cast<int>(reloaded.code), reloaded_output.c_str());
    CHECK(reloaded.ok());
    CHECK(!reloaded_output.empty());
}

void test_late_cancel_of_old_request_does_not_cancel_new_request(
    const std::string& model_path) {
    LlamaCppEngine engine;
    ModelDescriptor model;
    model.id = "stories260K";
    model.local_path = model_path;
    model.format = "gguf";
    CHECK(engine.load_model(model).ok());

    std::string old_output;
    auto old = engine.generate(
        make_request("req-old", 8), [&](const std::string& delta) { old_output += delta; });
    CHECK(old.ok());

    std::mutex sync_mutex;
    std::condition_variable sync_cv;
    bool new_token_seen = false;
    bool late_cancel_done = false;
    std::thread late_canceller([&] {
        {
            std::unique_lock<std::mutex> lock(sync_mutex);
            sync_cv.wait_for(lock, std::chrono::seconds(10), [&] { return new_token_seen; });
        }
        engine.cancel("req-old");
        {
            std::lock_guard<std::mutex> lock(sync_mutex);
            late_cancel_done = true;
        }
        sync_cv.notify_all();
    });

    std::string new_output;
    auto fresh = engine.generate(
        make_request("req-new", 16), [&](const std::string& delta) {
            new_output += delta;
            std::unique_lock<std::mutex> lock(sync_mutex);
            if (!new_token_seen) {
                new_token_seen = true;
                sync_cv.notify_all();
                sync_cv.wait_for(lock, std::chrono::seconds(10),
                                 [&] { return late_cancel_done; });
            }
        });
    late_canceller.join();

    std::printf("late-cancel-old status=%d output=[%s]\n",
                static_cast<int>(fresh.code), new_output.c_str());
    CHECK(new_token_seen);
    CHECK(fresh.ok());
    CHECK(!new_output.empty());
    CHECK(engine.unload_model().ok());
}

void test_runtime_with_llama_engine(const std::string& model_path) {
    Runtime runtime(std::make_unique<LlamaCppEngine>());
    ModelDescriptor model;
    model.id = "stories260K";
    model.local_path = model_path;
    CHECK(runtime.load_model(model).ok());
    CHECK(runtime.state() == RuntimeState::ModelLoaded);

    GenerationRequest request = make_request("runtime-req-1", 8);
    std::string output;
    auto result = runtime.generate(request, [&](const std::string& delta) { output += delta; });
    std::printf("runtime-generate status=%d output=[%s]\n",
                static_cast<int>(result.code), output.c_str());
    CHECK(result.ok());
    CHECK(!output.empty());
    CHECK(runtime.state() == RuntimeState::ModelLoaded);

    runtime.shutdown();
    CHECK(runtime.state() == RuntimeState::Stopped);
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

    test_real_model_inference(model_path);
    test_late_cancel_of_old_request_does_not_cancel_new_request(model_path);
    test_runtime_with_llama_engine(model_path);
    return edgemind_test::finish("llama_cpp_engine_integration_test");
}

#include "edgemind/runtime.h"
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace edgemind;

namespace {

int g_failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,     \
                         #cond);                                             \
            ++g_failures;                                                    \
            return;                                                          \
        }                                                                    \
    } while (false)

class ControlledEngine final : public IInferenceEngine {
public:
    Status load_model(const ModelDescriptor& model) override {
        std::lock_guard<std::mutex> lock(mutex_);
        ++load_calls;
        if (!load_result.ok()) return load_result;
        loaded = true;
        loaded_id = model.id;
        return Status::success();
    }

    Status unload_model() override {
        std::lock_guard<std::mutex> lock(mutex_);
        ++unload_calls;
        if (!unload_result.ok()) return unload_result;
        loaded = false;
        loaded_id.clear();
        return Status::success();
    }

    bool is_loaded() const noexcept override {
        std::lock_guard<std::mutex> lock(mutex_);
        return loaded;
    }

    Status generate(const GenerationRequest& request,
                    const TokenCallback& on_delta) override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ++generate_calls;
            generate_started = true;
            active_request = request.request_id;
        }
        cv_.notify_all();

        if (emit_before_block && on_delta) on_delta("first");

        Status result;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            if (block_generate) {
                cv_.wait(lock, [this] { return release_generate || cancel_requested; });
            }
            if (cancel_requested) {
                result = {ErrorCode::Cancelled, "cancelled"};
            } else {
                result = generate_result;
            }
            generate_finished = true;
        }
        cv_.notify_all();

        if (result.ok() && on_delta) on_delta("last");

        {
            std::lock_guard<std::mutex> lock(mutex_);
            active_request.clear();
        }
        return result;
    }

    void cancel(const std::string& request_id) noexcept override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (request_id == active_request) cancel_requested = true;
        }
        cv_.notify_all();
    }

    void wait_generation_started() {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return generate_started; });
    }

    void release_generation() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            release_generate = true;
        }
        cv_.notify_all();
    }

    Status load_result = Status::success();
    Status unload_result = Status::success();
    Status generate_result = Status::success();
    bool block_generate = false;
    bool emit_before_block = false;

    int load_calls = 0;
    int unload_calls = 0;
    int generate_calls = 0;
    bool loaded = false;
    std::string loaded_id;
    bool generate_started = false;
    bool generate_finished = false;
    bool release_generate = false;
    bool cancel_requested = false;
    std::string active_request;

private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
};

ModelDescriptor make_model(const std::string& id = "model-1") {
    ModelDescriptor model;
    model.id = id;
    model.local_path = "/tmp/mock.gguf";
    return model;
}

GenerationRequest make_request(const std::string& model_id = "model-1",
                               const std::string& request_id = "req-1") {
    GenerationRequest request;
    request.request_id = request_id;
    request.model_id = model_id;
    request.messages.push_back({"user", "hello"});
    return request;
}

void test_generate_before_load() {
    auto engine = std::make_unique<ControlledEngine>();
    Runtime runtime(std::move(engine));
    auto result = runtime.generate(make_request(), [](const std::string&) {});
    CHECK(result.code == ErrorCode::NotFound);
    CHECK(runtime.state() == RuntimeState::Created);
}

void test_wrong_model_id() {
    auto engine = std::make_unique<ControlledEngine>();
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());
    auto result = runtime.generate(make_request("other-model"),
                                   [](const std::string&) {});
    CHECK(result.code == ErrorCode::NotFound);
    CHECK(raw->generate_calls == 0);
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
}

void test_load_unload_and_duplicate_load() {
    auto engine = std::make_unique<ControlledEngine>();
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));

    auto unload_early = runtime.unload_model();
    CHECK(unload_early.code == ErrorCode::NotFound);

    CHECK(runtime.load_model(make_model()).ok());
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
    CHECK(raw->load_calls == 1);

    auto duplicate = runtime.load_model(make_model("model-2"));
    CHECK(duplicate.code == ErrorCode::Busy);
    CHECK(raw->load_calls == 1);
    CHECK(runtime.state() == RuntimeState::ModelLoaded);

    std::string output;
    CHECK(runtime.generate(make_request(), [&](const std::string& d) { output += d; }).ok());
    CHECK(output == "last");

    CHECK(runtime.unload_model().ok());
    CHECK(runtime.state() == RuntimeState::Ready);
    CHECK(raw->unload_calls == 1);
}

void test_concurrent_generate_busy() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->block_generate = true;
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    Status first_result;
    std::thread first([&] {
        first_result = runtime.generate(make_request("model-1", "req-1"),
                                        [](const std::string&) {});
    });
    raw->wait_generation_started();

    auto second = runtime.generate(make_request("model-1", "req-2"),
                                   [](const std::string&) {});
    CHECK(second.code == ErrorCode::Busy);
    CHECK(runtime.state() == RuntimeState::Busy);

    raw->release_generation();
    first.join();
    CHECK(first_result.ok());
    CHECK(raw->generate_calls == 1);
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
}

void test_unload_during_generation_busy() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->block_generate = true;
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    Status result;
    std::thread worker([&] {
        result = runtime.generate(make_request(), [](const std::string&) {});
    });
    raw->wait_generation_started();

    auto unload = runtime.unload_model();
    CHECK(unload.code == ErrorCode::Busy);
    CHECK(raw->unload_calls == 0);

    raw->release_generation();
    worker.join();
    CHECK(result.ok());
    CHECK(runtime.unload_model().ok());
    CHECK(raw->unload_calls == 1);
}

void test_shutdown_during_generation() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->block_generate = true;
    auto* raw = engine.get();
    auto runtime = std::make_unique<Runtime>(std::move(engine));
    CHECK(runtime->load_model(make_model()).ok());

    Status result;
    std::thread worker([&] {
        result = runtime->generate(make_request(), [](const std::string&) {});
    });
    raw->wait_generation_started();

    runtime->shutdown();
    worker.join();

    CHECK(result.code == ErrorCode::Cancelled);
    CHECK(raw->unload_calls == 1);
    CHECK(runtime->state() == RuntimeState::Stopped);

    auto after = runtime->generate(make_request(), [](const std::string&) {});
    CHECK(after.code == ErrorCode::Busy);
    runtime.reset();
}

void test_repeated_shutdown() {
    auto engine = std::make_unique<ControlledEngine>();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    runtime.shutdown();
    CHECK(runtime.state() == RuntimeState::Stopped);
    runtime.shutdown();
    CHECK(runtime.state() == RuntimeState::Stopped);

    auto load = runtime.load_model(make_model());
    CHECK(load.code == ErrorCode::Busy);

}

void test_cancel_during_generation() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->block_generate = true;
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    Status result;
    std::thread worker([&] {
        result = runtime.generate(make_request("model-1", "req-cancel"),
                                  [](const std::string&) {});
    });
    raw->wait_generation_started();

    runtime.cancel("unknown-request");
    CHECK(runtime.state() == RuntimeState::Busy);
    runtime.cancel("req-cancel");
    worker.join();

    CHECK(result.code == ErrorCode::Cancelled);
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
    CHECK(runtime.unload_model().ok());
}

void test_generation_failure_and_recovery() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->generate_result = {ErrorCode::InferenceFailed, "mock failure"};
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    auto failed = runtime.generate(make_request(), [](const std::string&) {});
    CHECK(failed.code == ErrorCode::InferenceFailed);
    CHECK(runtime.state() == RuntimeState::ModelLoaded);

    raw->generate_result = Status::success();
    std::string output;
    auto recovered = runtime.generate(make_request("model-1", "req-2"),
                                      [&](const std::string& d) { output += d; });
    CHECK(recovered.ok());
    CHECK(output == "last");
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
}

void test_load_failure_and_recovery() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->load_result = {ErrorCode::ModelLoadFailed, "mock load failure"};
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));

    auto failed = runtime.load_model(make_model());
    CHECK(failed.code == ErrorCode::ModelLoadFailed);
    CHECK(runtime.state() == RuntimeState::Error);

    auto generate = runtime.generate(make_request(), [](const std::string&) {});
    CHECK(generate.code == ErrorCode::NotFound);

    raw->load_result = Status::success();
    CHECK(runtime.load_model(make_model()).ok());
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
}

void test_callback_reentrancy_and_lifetime() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->block_generate = true;
    engine->emit_before_block = true;
    auto* raw = engine.get();
    auto runtime = std::make_unique<Runtime>(std::move(engine));
    CHECK(runtime->load_model(make_model()).ok());

    Runtime* rt = runtime.get();
    int callback_count = 0;
    RuntimeState state_in_callback = RuntimeState::Created;
    ErrorCode unload_in_callback = ErrorCode::Ok;

    Status result;
    std::thread worker([&] {
        result = rt->generate(make_request(), [&](const std::string&) {
            ++callback_count;
            state_in_callback = rt->state();
            unload_in_callback = rt->unload_model().code;
            if (callback_count == 1) rt->shutdown();
        });
    });
    raw->wait_generation_started();
    raw->release_generation();
    worker.join();

    CHECK(callback_count == 1);
    CHECK(state_in_callback == RuntimeState::Busy);
    CHECK(unload_in_callback == ErrorCode::Busy);
    CHECK(result.code == ErrorCode::Cancelled);
    CHECK(rt->state() == RuntimeState::Stopped);
    CHECK(raw->unload_calls == 1);
    runtime.reset();
}

struct DestructionRecorder {
    std::mutex mutex;
    std::vector<std::string> events;

    void record(const std::string& event) {
        std::lock_guard<std::mutex> lock(mutex);
        events.push_back(event);
    }

    std::vector<std::string> snapshot() {
        std::lock_guard<std::mutex> lock(mutex);
        return events;
    }
};

class RecordingEngine final : public IInferenceEngine {
public:
    explicit RecordingEngine(std::shared_ptr<DestructionRecorder> recorder)
        : recorder_(std::move(recorder)) {}
    ~RecordingEngine() override { recorder_->record("engine_destroyed"); }

    Status load_model(const ModelDescriptor&) override {
        loaded_ = true;
        return Status::success();
    }
    Status unload_model() override {
        recorder_->record("engine_unloaded");
        loaded_ = false;
        return Status::success();
    }
    bool is_loaded() const noexcept override { return loaded_; }
    Status generate(const GenerationRequest& request,
                    const TokenCallback& on_delta) override {
        if (on_delta) on_delta("token");
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this] { return release_; });
        }
        recorder_->record("generate_returned");
        if (cancelled_) return {ErrorCode::Cancelled, "cancelled"};
        return Status::success();
    }
    void cancel(const std::string& request_id) noexcept override {
        recorder_->record("cancel_called:" + request_id);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            release_ = true;
            cancelled_ = true;
        }
        cv_.notify_all();
    }

private:
    std::shared_ptr<DestructionRecorder> recorder_;
    bool loaded_ = false;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool release_ = false;
    bool cancelled_ = false;
};

void test_destruction_waits_for_generation() {
    auto recorder = std::make_shared<DestructionRecorder>();
    auto engine = std::make_unique<RecordingEngine>(recorder);
    auto runtime = std::make_unique<Runtime>(std::move(engine));
    CHECK(runtime->load_model(make_model()).ok());

    Runtime* rt = runtime.get();
    int callback_count = 0;
    bool callback_seen = false;
    std::mutex callback_mutex;
    std::condition_variable callback_cv;
    Status result;
    std::thread worker([&] {
        result = rt->generate(make_request(), [&](const std::string&) {
            std::lock_guard<std::mutex> lock(callback_mutex);
            ++callback_count;
            callback_seen = true;
            callback_cv.notify_all();
        });
    });
    {
        std::unique_lock<std::mutex> lock(callback_mutex);
        callback_cv.wait(lock, [&] { return callback_seen; });
    }

    std::thread destroyer([&] { runtime.reset(); });

    destroyer.join();
    worker.join();

    CHECK(recorder->snapshot().size() == 4);
    CHECK(recorder->snapshot()[0] == "cancel_called:req-1");
    CHECK(recorder->snapshot()[1] == "generate_returned");
    CHECK(recorder->snapshot()[2] == "engine_unloaded");
    CHECK(recorder->snapshot()[3] == "engine_destroyed");
    CHECK(callback_count == 1);
    CHECK(result.code == ErrorCode::Cancelled);
}

} // namespace

int main() {
    test_generate_before_load();
    test_wrong_model_id();
    test_load_unload_and_duplicate_load();
    test_concurrent_generate_busy();
    test_unload_during_generation_busy();
    test_shutdown_during_generation();
    test_repeated_shutdown();
    test_cancel_during_generation();
    test_generation_failure_and_recovery();
    test_load_failure_and_recovery();
    test_callback_reentrancy_and_lifetime();
    test_destruction_waits_for_generation();

    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("runtime_lifecycle_test: all checks passed\n");
    return 0;
}

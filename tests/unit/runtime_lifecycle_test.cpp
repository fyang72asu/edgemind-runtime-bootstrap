#include "edgemind/runtime.h"
#include "test_check.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace edgemind;

namespace {

constexpr auto kTestTimeout = std::chrono::seconds(5);

class EventRecorder {
public:
    void record(const std::string& event) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            events_.push_back(event);
        }
        cv_.notify_all();
    }

    bool wait_for(const std::string& event) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, kTestTimeout, [&] {
            return std::find(events_.begin(), events_.end(), event) != events_.end();
        });
    }

    bool wait_for_count(const std::string& event, std::size_t count) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, kTestTimeout, [&] {
            return static_cast<std::size_t>(
                       std::count(events_.begin(), events_.end(), event)) >= count;
        });
    }

    std::size_t count(const std::string& event) {
        std::lock_guard<std::mutex> lock(mutex_);
        return static_cast<std::size_t>(
            std::count(events_.begin(), events_.end(), event));
    }

    std::vector<std::string> snapshot() {
        std::lock_guard<std::mutex> lock(mutex_);
        return events_;
    }

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<std::string> events_;
};

std::size_t index_of(const std::vector<std::string>& events, const std::string& event) {
    auto it = std::find(events.begin(), events.end(), event);
    if (it == events.end()) return events.size();
    return static_cast<std::size_t>(it - events.begin());
}

class ControlledEngine final : public IInferenceEngine {
public:
    ControlledEngine() : recorder_(std::make_shared<EventRecorder>()) {}

    void set_load_result(Status result) {
        std::lock_guard<std::mutex> lock(mutex_);
        load_result_ = std::move(result);
    }
    void set_unload_result(Status result) {
        std::lock_guard<std::mutex> lock(mutex_);
        unload_result_ = std::move(result);
    }
    void set_generate_result(Status result) {
        std::lock_guard<std::mutex> lock(mutex_);
        generate_result_ = std::move(result);
    }
    void set_throw_on_load(bool value) {
        std::lock_guard<std::mutex> lock(mutex_);
        throw_on_load_ = value;
    }
    void set_throw_on_unload(bool value) {
        std::lock_guard<std::mutex> lock(mutex_);
        throw_on_unload_ = value;
    }
    void set_fail_first_unload(bool value) {
        std::lock_guard<std::mutex> lock(mutex_);
        fail_first_unload_ = value;
    }
    void set_throw_on_generate(bool value) {
        std::lock_guard<std::mutex> lock(mutex_);
        throw_on_generate_ = value;
    }
    void set_simulate_partial_load(bool value) {
        std::lock_guard<std::mutex> lock(mutex_);
        simulate_partial_load_ = value;
    }
    void set_block_load(bool value) {
        std::lock_guard<std::mutex> lock(mutex_);
        block_load_ = value;
    }
    void set_block_unload(bool value) {
        std::lock_guard<std::mutex> lock(mutex_);
        block_unload_ = value;
    }
    void set_block_generate(bool value) {
        std::lock_guard<std::mutex> lock(mutex_);
        block_generate_ = value;
    }
    void set_auto_unblock_on_cancel(bool value) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto_unblock_on_cancel_ = value;
    }
    void set_emit_before_block(bool value) {
        std::lock_guard<std::mutex> lock(mutex_);
        emit_before_block_ = value;
    }

    Status load_model(const ModelDescriptor& model) override {
        std::unique_lock<std::mutex> lock(mutex_);
        ++load_calls_;
        load_started_ = true;
        cv_.notify_all();
        if (block_load_) {
            cv_.wait(lock, [this] { return release_load_; });
        }
        if (simulate_partial_load_) partial_resources_ = 1;
        if (throw_on_load_) {
            partial_resources_ = 0;
            ++load_cleanups_;
            loaded_ = false;
            loaded_id_.clear();
            lock.unlock();
            recorder_->record("load_threw");
            throw std::runtime_error("mock load exception");
        }
        if (!load_result_.ok()) {
            Status result = load_result_;
            partial_resources_ = 0;
            ++load_cleanups_;
            loaded_ = false;
            loaded_id_.clear();
            lock.unlock();
            recorder_->record("load_failed");
            return result;
        }
        loaded_ = true;
        loaded_id_ = model.id;
        lock.unlock();
        recorder_->record("load_returned");
        return Status::success();
    }

    Status unload_model() override {
        std::unique_lock<std::mutex> lock(mutex_);
        ++unload_calls_;
        if (unload_in_progress_) unload_overlap_ = true;
        unload_in_progress_ = true;
        unload_started_ = true;
        cv_.notify_all();
        if (block_unload_) {
            cv_.wait(lock, [this] { return release_unload_; });
        }
        if (throw_on_unload_) {
            unload_in_progress_ = false;
            lock.unlock();
            recorder_->record("unload_threw");
            throw std::runtime_error("mock unload exception");
        }
        Status configured = unload_result_;
        if (fail_first_unload_ && unload_calls_ == 1) {
            configured = {ErrorCode::Internal, "mock first unload failure"};
        }
        if (!configured.ok()) {
            unload_in_progress_ = false;
            lock.unlock();
            recorder_->record("unload_failed");
            return configured;
        }
        loaded_ = false;
        loaded_id_.clear();
        unload_in_progress_ = false;
        lock.unlock();
        recorder_->record("unload_returned");
        return Status::success();
    }

    bool is_loaded() const noexcept override {
        std::lock_guard<std::mutex> lock(mutex_);
        return loaded_;
    }

    Status generate(const GenerationRequest& request,
                    const TokenCallback& on_delta) override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ++generate_calls_;
            active_request_ = request.request_id;
            cancel_requested_ = false;
            generate_started_ = true;
        }
        cv_.notify_all();
        recorder_->record("generate_started");

        if (emit_before_block_ && on_delta) on_delta("first");

        Status result;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            if (block_generate_) {
                cv_.wait(lock, [this] {
                    return release_generate_ ||
                           (auto_unblock_on_cancel_ && cancel_requested_);
                });
            }
            if (throw_on_generate_) {
                active_request_.clear();
                generate_finished_ = true;
                lock.unlock();
                cv_.notify_all();
                recorder_->record("generate_threw");
                throw std::runtime_error("mock generate exception");
            }
            if (cancel_requested_) {
                result = {ErrorCode::Cancelled, "cancelled"};
            } else {
                result = generate_result_;
            }
            active_request_.clear();
            generate_finished_ = true;
        }
        cv_.notify_all();
        recorder_->record("generate_returned");
        if (result.ok() && on_delta) on_delta("last");
        return result;
    }

    void cancel(const std::string& request_id) noexcept override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ++cancel_calls_;
            if (request_id == active_request_) cancel_requested_ = true;
        }
        cv_.notify_all();
        try {
            recorder_->record("cancel_called:" + request_id);
        } catch (...) {
        }
    }

    std::shared_ptr<EventRecorder> recorder() { return recorder_; }

    bool wait_generation_started() {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, kTestTimeout, [this] { return generate_started_; });
    }
    bool wait_load_started() {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, kTestTimeout, [this] { return load_started_; });
    }
    bool wait_unload_started() {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, kTestTimeout, [this] { return unload_started_; });
    }
    void release_generate_gate() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            release_generate_ = true;
        }
        cv_.notify_all();
    }
    void release_load_gate() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            release_load_ = true;
        }
        cv_.notify_all();
    }
    void release_unload_gate() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            release_unload_ = true;
        }
        cv_.notify_all();
    }

    int load_calls() { std::lock_guard<std::mutex> lock(mutex_); return load_calls_; }
    int unload_calls() { std::lock_guard<std::mutex> lock(mutex_); return unload_calls_; }
    int generate_calls() { std::lock_guard<std::mutex> lock(mutex_); return generate_calls_; }
    int cancel_calls() { std::lock_guard<std::mutex> lock(mutex_); return cancel_calls_; }
    bool model_loaded() { std::lock_guard<std::mutex> lock(mutex_); return loaded_; }
    std::string model_id() { std::lock_guard<std::mutex> lock(mutex_); return loaded_id_; }
    int partial_resources() { std::lock_guard<std::mutex> lock(mutex_); return partial_resources_; }
    int load_cleanups() { std::lock_guard<std::mutex> lock(mutex_); return load_cleanups_; }
    bool unload_overlap_detected() { std::lock_guard<std::mutex> lock(mutex_); return unload_overlap_; }

private:
    std::shared_ptr<EventRecorder> recorder_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;

    Status load_result_ = Status::success();
    Status unload_result_ = Status::success();
    Status generate_result_ = Status::success();
    bool throw_on_load_ = false;
    bool throw_on_unload_ = false;
    bool fail_first_unload_ = false;
    bool throw_on_generate_ = false;
    bool simulate_partial_load_ = false;
    bool block_load_ = false;
    bool block_unload_ = false;
    bool block_generate_ = false;
    bool auto_unblock_on_cancel_ = true;
    bool emit_before_block_ = false;

    int load_calls_ = 0;
    int unload_calls_ = 0;
    int generate_calls_ = 0;
    int cancel_calls_ = 0;
    bool loaded_ = false;
    std::string loaded_id_;
    bool unload_in_progress_ = false;
    bool unload_overlap_ = false;
    int partial_resources_ = 0;
    int load_cleanups_ = 0;
    bool load_started_ = false;
    bool unload_started_ = false;
    bool generate_started_ = false;
    bool generate_finished_ = false;
    bool release_load_ = false;
    bool release_unload_ = false;
    bool release_generate_ = false;
    bool cancel_requested_ = false;
    std::string active_request_;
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

bool wait_for_state(Runtime& runtime, RuntimeState expected) {
    const auto deadline = std::chrono::steady_clock::now() + kTestTimeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (runtime.state() == expected) return true;
        std::this_thread::yield();
    }
    return runtime.state() == expected;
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
    CHECK(raw->generate_calls() == 0);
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
    CHECK(raw->load_calls() == 1);

    auto duplicate = runtime.load_model(make_model("model-2"));
    CHECK(duplicate.code == ErrorCode::Busy);
    CHECK(raw->load_calls() == 1);
    CHECK(runtime.state() == RuntimeState::ModelLoaded);

    std::string output;
    CHECK(runtime.generate(make_request(), [&](const std::string& d) { output += d; }).ok());
    CHECK(output == "last");

    CHECK(runtime.unload_model().ok());
    CHECK(runtime.state() == RuntimeState::Ready);
    CHECK(raw->unload_calls() == 1);
}

void test_concurrent_generate_busy() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_block_generate(true);
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    Status first_result;
    std::thread first([&] {
        first_result = runtime.generate(make_request("model-1", "req-1"),
                                        [](const std::string&) {});
    });
    const bool started = raw->wait_generation_started();

    auto second = runtime.generate(make_request("model-1", "req-2"),
                                   [](const std::string&) {});
    const RuntimeState during_state = runtime.state();

    raw->release_generate_gate();
    first.join();

    CHECK(started);
    CHECK(second.code == ErrorCode::Busy);
    CHECK(during_state == RuntimeState::Busy);
    CHECK(first_result.ok());
    CHECK(raw->generate_calls() == 1);
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
}

void test_unload_during_generation_busy() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_block_generate(true);
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    Status result;
    std::thread worker([&] {
        result = runtime.generate(make_request(), [](const std::string&) {});
    });
    const bool started = raw->wait_generation_started();

    auto unload = runtime.unload_model();
    const int unload_calls_during = raw->unload_calls();

    raw->release_generate_gate();
    worker.join();

    CHECK(started);
    CHECK(unload.code == ErrorCode::Busy);
    CHECK(unload_calls_during == 0);
    CHECK(result.ok());
    CHECK(runtime.unload_model().ok());
    CHECK(raw->unload_calls() == 1);
}

void test_shutdown_during_generation() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_block_generate(true);
    auto* raw = engine.get();
    auto runtime = std::make_unique<Runtime>(std::move(engine));
    CHECK(runtime->load_model(make_model()).ok());

    Status result;
    std::thread worker([&] {
        result = runtime->generate(make_request(), [](const std::string&) {});
    });
    const bool started = raw->wait_generation_started();

    runtime->shutdown();
    worker.join();

    CHECK(started);
    CHECK(result.code == ErrorCode::Cancelled);
    CHECK(raw->unload_calls() == 1);
    CHECK(runtime->state() == RuntimeState::Stopped);

    auto after = runtime->generate(make_request(), [](const std::string&) {});
    CHECK(after.code == ErrorCode::Busy);
    runtime.reset();
}

void test_shutdown_waits_for_generation_completion() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_block_generate(true);
    engine->set_auto_unblock_on_cancel(false);
    auto* raw = engine.get();
    auto recorder = raw->recorder();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    Status gen_result;
    int callback_count = 0;
    std::thread worker([&] {
        gen_result = runtime.generate(make_request(), [&](const std::string&) {
            ++callback_count;
        });
    });
    const bool started = raw->wait_generation_started();

    std::thread shutdown_thread([&] {
        recorder->record("shutdown_entered");
        runtime.shutdown();
        recorder->record("shutdown_returned");
    });

    const bool cancel_seen = recorder->wait_for("cancel_called:req-1");
    const RuntimeState state_before_release = runtime.state();
    const int unload_before_release = raw->unload_calls();

    raw->release_generate_gate();
    worker.join();
    shutdown_thread.join();

    CHECK(started);
    CHECK(cancel_seen);
    CHECK(state_before_release == RuntimeState::Stopping);
    CHECK(unload_before_release == 0);
    CHECK(gen_result.code == ErrorCode::Cancelled);
    CHECK(callback_count == 0);
    CHECK(raw->unload_calls() == 1);
    CHECK(runtime.state() == RuntimeState::Stopped);

    const auto events = recorder->snapshot();
    const std::size_t cancel_idx = index_of(events, "cancel_called:req-1");
    const std::size_t generated_idx = index_of(events, "generate_returned");
    const std::size_t unload_idx = index_of(events, "unload_returned");
    const std::size_t shutdown_idx = index_of(events, "shutdown_returned");
    CHECK(cancel_idx < generated_idx);
    CHECK(generated_idx < unload_idx);
    CHECK(unload_idx < shutdown_idx);
}

void test_concurrent_shutdown() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_block_generate(true);
    engine->set_auto_unblock_on_cancel(false);
    auto* raw = engine.get();
    auto recorder = raw->recorder();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    Status gen_result;
    std::thread worker([&] {
        gen_result = runtime.generate(make_request(), [](const std::string&) {});
    });
    const bool started = raw->wait_generation_started();

    std::thread shutdown_a([&] {
        recorder->record("shutdown_a_entered");
        runtime.shutdown();
        recorder->record("shutdown_a_returned");
    });
    std::thread shutdown_b([&] {
        recorder->record("shutdown_b_entered");
        runtime.shutdown();
        recorder->record("shutdown_b_returned");
    });

    const bool cancel_seen = recorder->wait_for("cancel_called:req-1");
    const bool both_entered =
        recorder->wait_for_count("shutdown_a_entered", 1) &&
        recorder->wait_for_count("shutdown_b_entered", 1);
    const RuntimeState state_while_blocked = runtime.state();

    raw->release_generate_gate();
    worker.join();
    shutdown_a.join();
    shutdown_b.join();

    CHECK(started);
    CHECK(cancel_seen);
    CHECK(both_entered);
    CHECK(state_while_blocked == RuntimeState::Stopping);
    CHECK(gen_result.code == ErrorCode::Cancelled);
    CHECK(raw->cancel_calls() >= 1);
    CHECK(raw->unload_calls() == 1);
    CHECK(runtime.state() == RuntimeState::Stopped);
    CHECK(recorder->count("shutdown_a_returned") == 1);
    CHECK(recorder->count("shutdown_b_returned") == 1);
    CHECK(recorder->count("unload_returned") == 1);
}

void test_repeated_shutdown() {
    auto engine = std::make_unique<ControlledEngine>();
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    runtime.shutdown();
    CHECK(runtime.state() == RuntimeState::Stopped);
    runtime.shutdown();
    CHECK(runtime.state() == RuntimeState::Stopped);
    CHECK(raw->unload_calls() == 1);

    auto load = runtime.load_model(make_model());
    CHECK(load.code == ErrorCode::Busy);
}

void test_cancel_during_generation() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_block_generate(true);
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    Status result;
    std::thread worker([&] {
        result = runtime.generate(make_request("model-1", "req-cancel"),
                                  [](const std::string&) {});
    });
    const bool started = raw->wait_generation_started();

    runtime.cancel("unknown-request");
    const RuntimeState after_unknown = runtime.state();
    runtime.cancel("req-cancel");
    worker.join();

    CHECK(started);
    CHECK(after_unknown == RuntimeState::Busy);
    CHECK(result.code == ErrorCode::Cancelled);
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
    CHECK(runtime.unload_model().ok());
}

void test_generation_failure_and_recovery() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_generate_result({ErrorCode::InferenceFailed, "mock failure"});
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    auto failed = runtime.generate(make_request(), [](const std::string&) {});
    CHECK(failed.code == ErrorCode::InferenceFailed);
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
    CHECK(raw->model_loaded());

    raw->set_generate_result(Status::success());
    std::string output;
    auto recovered = runtime.generate(make_request("model-1", "req-2"),
                                      [&](const std::string& d) { output += d; });
    CHECK(recovered.ok());
    CHECK(output == "last");
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
}

void test_load_failure_partial_cleanup_and_recovery() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_simulate_partial_load(true);
    engine->set_load_result({ErrorCode::ModelLoadFailed, "mock load failure"});
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));

    auto failed = runtime.load_model(make_model());
    CHECK(failed.code == ErrorCode::ModelLoadFailed);
    CHECK(runtime.state() == RuntimeState::Error);
    CHECK(!raw->model_loaded());
    CHECK(raw->partial_resources() == 0);
    CHECK(raw->load_cleanups() == 1);

    auto generate = runtime.generate(make_request(), [](const std::string&) {});
    CHECK(generate.code == ErrorCode::NotFound);

    raw->set_simulate_partial_load(false);
    raw->set_load_result(Status::success());
    CHECK(runtime.load_model(make_model()).ok());
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
    CHECK(raw->model_loaded());
    CHECK(raw->load_calls() == 2);
}

void test_load_exception_cleanup_and_retry() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_simulate_partial_load(true);
    engine->set_throw_on_load(true);
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));

    auto failed = runtime.load_model(make_model());
    CHECK(failed.code == ErrorCode::Internal);
    CHECK(runtime.state() == RuntimeState::Error);
    CHECK(!raw->model_loaded());
    CHECK(raw->partial_resources() == 0);
    CHECK(raw->load_cleanups() == 1);

    raw->set_throw_on_load(false);
    raw->set_simulate_partial_load(false);
    CHECK(runtime.load_model(make_model()).ok());
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
    CHECK(raw->model_loaded());
    CHECK(runtime.unload_model().ok());
}

void test_shutdown_after_failed_load_does_not_unload() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_simulate_partial_load(true);
    engine->set_load_result({ErrorCode::ModelLoadFailed, "mock load failure"});
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));

    auto failed = runtime.load_model(make_model());
    CHECK(!failed.ok());
    CHECK(raw->load_cleanups() == 1);

    runtime.shutdown();
    CHECK(runtime.state() == RuntimeState::Stopped);
    CHECK(raw->unload_calls() == 0);
}

void test_unload_failure_retains_tracking_and_retry() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_unload_result({ErrorCode::Internal, "mock unload failure"});
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    auto failed = runtime.unload_model();
    CHECK(failed.code == ErrorCode::Internal);
    CHECK(runtime.state() == RuntimeState::Error);
    CHECK(raw->model_loaded());
    CHECK(raw->model_id() == "model-1");
    CHECK(raw->unload_calls() == 1);

    auto generate = runtime.generate(make_request(), [](const std::string&) {});
    CHECK(generate.code == ErrorCode::NotFound);
    auto load = runtime.load_model(make_model("model-2"));
    CHECK(load.code == ErrorCode::Busy);

    raw->set_unload_result(Status::success());
    CHECK(runtime.unload_model().ok());
    CHECK(runtime.state() == RuntimeState::Ready);
    CHECK(!raw->model_loaded());
    CHECK(raw->unload_calls() == 2);
    CHECK(runtime.unload_model().code == ErrorCode::NotFound);

    runtime.shutdown();
    CHECK(raw->unload_calls() == 2);
}

void test_unload_exception_and_shutdown_teardown() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_throw_on_unload(true);
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    auto failed = runtime.unload_model();
    CHECK(failed.code == ErrorCode::Internal);
    CHECK(runtime.state() == RuntimeState::Error);
    CHECK(raw->model_loaded());
    CHECK(raw->unload_calls() == 1);

    raw->set_throw_on_unload(false);
    runtime.shutdown();
    CHECK(runtime.state() == RuntimeState::Stopped);
    CHECK(raw->unload_calls() == 2);

    runtime.shutdown();
    CHECK(raw->unload_calls() == 2);
    CHECK(runtime.state() == RuntimeState::Stopped);
}

void test_shutdown_after_failed_unload_single_retry() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_unload_result({ErrorCode::Internal, "mock unload failure"});
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    auto failed = runtime.unload_model();
    CHECK(failed.code == ErrorCode::Internal);
    CHECK(runtime.state() == RuntimeState::Error);
    CHECK(raw->unload_calls() == 1);

    runtime.shutdown();
    CHECK(runtime.state() == RuntimeState::Stopped);
    CHECK(raw->unload_calls() == 2);
    runtime.shutdown();
    CHECK(raw->unload_calls() == 2);
}

void test_generate_exception_recovery() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_throw_on_generate(true);
    auto* raw = engine.get();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    auto failed = runtime.generate(make_request(), [](const std::string&) {});
    CHECK(failed.code == ErrorCode::Internal);
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
    CHECK(raw->model_loaded());

    raw->set_throw_on_generate(false);
    std::string output;
    auto recovered = runtime.generate(make_request("model-1", "req-2"),
                                      [&](const std::string& d) { output += d; });
    CHECK(recovered.ok());
    CHECK(output == "last");
    CHECK(runtime.state() == RuntimeState::ModelLoaded);
    CHECK(runtime.unload_model().ok());
}

void test_null_engine_behavior() {
    Runtime runtime(nullptr);
    CHECK(runtime.state() == RuntimeState::Created);
    CHECK(runtime.load_model(make_model()).code == ErrorCode::Internal);
    CHECK(runtime.unload_model().code == ErrorCode::Internal);
    CHECK(runtime.generate(make_request(), [](const std::string&) {}).code ==
          ErrorCode::Internal);
    runtime.cancel("req-1");
    runtime.shutdown();
    CHECK(runtime.state() == RuntimeState::Stopped);
    runtime.shutdown();
    CHECK(runtime.state() == RuntimeState::Stopped);
}

void test_shutdown_while_load_blocked() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_block_load(true);
    engine->set_simulate_partial_load(true);
    auto* raw = engine.get();
    auto recorder = raw->recorder();
    Runtime runtime(std::move(engine));

    Status load_result;
    std::thread loader([&] {
        load_result = runtime.load_model(make_model());
        recorder->record("load_thread_returned");
    });
    const bool load_started = raw->wait_load_started();

    if (!load_started) {
        raw->release_load_gate();
        loader.join();
        CHECK(false);
    }

    std::thread shutdown_thread([&] {
        recorder->record("shutdown_entered");
        runtime.shutdown();
        recorder->record("shutdown_returned");
    });

    const bool stopping = wait_for_state(runtime, RuntimeState::Stopping);
    raw->release_load_gate();
    loader.join();
    shutdown_thread.join();

    CHECK(load_started);
    CHECK(stopping);
    CHECK(load_result.ok());
    CHECK(raw->load_calls() == 1);
    CHECK(raw->unload_calls() == 1);
    CHECK(runtime.state() == RuntimeState::Stopped);

    const auto events = recorder->snapshot();
    const std::size_t load_idx = index_of(events, "load_returned");
    const std::size_t unload_idx = index_of(events, "unload_returned");
    const std::size_t shutdown_idx = index_of(events, "shutdown_returned");
    CHECK(load_idx < unload_idx);
    CHECK(unload_idx < shutdown_idx);
}

void test_shutdown_while_unload_blocked() {
    auto engine = std::make_unique<ControlledEngine>();
    auto* raw = engine.get();
    auto recorder = raw->recorder();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    raw->set_block_unload(true);
    Status unload_result;
    std::thread unloader([&] {
        unload_result = runtime.unload_model();
        recorder->record("unload_thread_returned");
    });
    const bool unload_started = raw->wait_unload_started();

    if (!unload_started) {
        raw->release_unload_gate();
        unloader.join();
        CHECK(false);
    }

    std::thread shutdown_thread([&] {
        recorder->record("shutdown_entered");
        runtime.shutdown();
        recorder->record("shutdown_returned");
    });

    const bool stopping = wait_for_state(runtime, RuntimeState::Stopping);
    raw->release_unload_gate();
    unloader.join();
    shutdown_thread.join();

    CHECK(unload_started);
    CHECK(stopping);
    CHECK(unload_result.ok());
    CHECK(raw->unload_calls() == 1);
    CHECK(runtime.state() == RuntimeState::Stopped);

    const auto events = recorder->snapshot();
    const std::size_t unload_idx = index_of(events, "unload_returned");
    const std::size_t shutdown_idx = index_of(events, "shutdown_returned");
    CHECK(unload_idx < shutdown_idx);
    CHECK(recorder->count("unload_returned") == 1);
}

void test_callback_reentrancy_and_lifetime() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_block_generate(true);
    engine->set_emit_before_block(true);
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
    const bool started = raw->wait_generation_started();
    raw->release_generate_gate();
    worker.join();

    CHECK(started);
    CHECK(callback_count == 1);
    CHECK(state_in_callback == RuntimeState::Busy);
    CHECK(unload_in_callback == ErrorCode::Busy);
    CHECK(result.code == ErrorCode::Cancelled);
    CHECK(rt->state() == RuntimeState::Stopped);
    CHECK(raw->unload_calls() == 1);
    runtime.reset();
}


class ResourceTracker {
public:
    void record(const std::string& event) {
        std::lock_guard<std::mutex> lock(mutex_);
        events_.push_back(event);
    }
    void partial_allocated() {
        std::lock_guard<std::mutex> lock(mutex_);
        ++partial_resources_;
        events_.push_back("partial_allocated");
    }
    void partial_released() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (partial_resources_ > 0) {
            --partial_resources_;
            ++partial_cleanups_;
            events_.push_back("partial_released");
        }
    }
    void model_acquired() {
        std::lock_guard<std::mutex> lock(mutex_);
        ++live_models_;
        ++model_acquires_;
        events_.push_back("model_acquired");
    }
    void model_released(const std::string& source) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (live_models_ > 0) {
            --live_models_;
            ++model_releases_;
            events_.push_back("model_released_" + source);
        } else {
            ++double_releases_;
            events_.push_back("double_release_detected");
        }
    }
    void unload_called() {
        std::lock_guard<std::mutex> lock(mutex_);
        ++unload_calls_;
        events_.push_back("unload_called");
    }
    void engine_destroyed() {
        std::lock_guard<std::mutex> lock(mutex_);
        ++engines_destroyed_;
        events_.push_back("engine_destroyed");
    }

    int live_models() { std::lock_guard<std::mutex> lock(mutex_); return live_models_; }
    int partial_resources() { std::lock_guard<std::mutex> lock(mutex_); return partial_resources_; }
    int partial_cleanups() { std::lock_guard<std::mutex> lock(mutex_); return partial_cleanups_; }
    int model_releases() { std::lock_guard<std::mutex> lock(mutex_); return model_releases_; }
    int double_releases() { std::lock_guard<std::mutex> lock(mutex_); return double_releases_; }
    int unload_calls() { std::lock_guard<std::mutex> lock(mutex_); return unload_calls_; }
    int engines_destroyed() { std::lock_guard<std::mutex> lock(mutex_); return engines_destroyed_; }
    std::vector<std::string> events() { std::lock_guard<std::mutex> lock(mutex_); return events_; }

private:
    std::mutex mutex_;
    std::vector<std::string> events_;
    int live_models_ = 0;
    int partial_resources_ = 0;
    int partial_cleanups_ = 0;
    int model_acquires_ = 0;
    int model_releases_ = 0;
    int double_releases_ = 0;
    int unload_calls_ = 0;
    int engines_destroyed_ = 0;
};

class ResourceTrackingEngine final : public IInferenceEngine {
public:
    enum class LoadMode { Success, FailAfterPartial, ThrowAfterPartial };

    explicit ResourceTrackingEngine(std::shared_ptr<ResourceTracker> tracker)
        : tracker_(std::move(tracker)) {}

    ~ResourceTrackingEngine() override {
        if (loaded_.load()) {
            tracker_->record("model_release_destructor");
            tracker_->model_released("destructor");
            loaded_.store(false);
        }
        tracker_->engine_destroyed();
    }

    void set_load_mode(LoadMode mode) { load_mode_ = mode; }
    void set_unload_should_fail(bool value) { unload_should_fail_ = value; }

    Status load_model(const ModelDescriptor& model) override {
        tracker_->record("load_called");
        if (load_mode_ != LoadMode::Success) {
            tracker_->partial_allocated();
            tracker_->partial_released();
            if (load_mode_ == LoadMode::ThrowAfterPartial) {
                tracker_->record("load_threw");
                throw std::runtime_error("mock load exception");
            }
            tracker_->record("load_failed");
            return {ErrorCode::ModelLoadFailed, "mock transactional load failure"};
        }
        tracker_->record("load_acquired");
        tracker_->model_acquired();
        loaded_model_id_ = model.id;
        loaded_.store(true);
        return Status::success();
    }

    Status unload_model() override {
        tracker_->unload_called();
        if (unload_should_fail_) {
            tracker_->record("unload_failed");
            return {ErrorCode::Internal, "mock unload failure"};
        }
        if (!loaded_.load()) {
            tracker_->record("unload_not_loaded");
            return {ErrorCode::NotFound, "No model loaded"};
        }
        tracker_->record("model_release_unload");
        tracker_->model_released("unload");
        loaded_.store(false);
        loaded_model_id_.clear();
        return Status::success();
    }

    bool is_loaded() const noexcept override { return loaded_.load(); }

    Status generate(const GenerationRequest&, const TokenCallback&) override {
        return {ErrorCode::Unsupported, "not implemented in resource mock"};
    }
    void cancel(const std::string&) noexcept override {}

private:
    std::shared_ptr<ResourceTracker> tracker_;
    LoadMode load_mode_ = LoadMode::Success;
    bool unload_should_fail_ = false;
    std::atomic<bool> loaded_{false};
    std::string loaded_model_id_;
};

void test_shutdown_races_failing_unload() {
    auto engine = std::make_unique<ControlledEngine>();
    engine->set_block_unload(true);
    engine->set_fail_first_unload(true);
    auto* raw = engine.get();
    auto recorder = raw->recorder();
    Runtime runtime(std::move(engine));
    CHECK(runtime.load_model(make_model()).ok());

    Status unload_result;
    std::thread unloader([&] {
        unload_result = runtime.unload_model();
    });
    const bool unload_started = raw->wait_unload_started();
    if (!unload_started) {
        raw->release_unload_gate();
        unloader.join();
        CHECK(false);
    }

    std::thread shutdown_thread([&] {
        recorder->record("shutdown_entered");
        runtime.shutdown();
        recorder->record("shutdown_returned");
    });

    const bool stopping = wait_for_state(runtime, RuntimeState::Stopping);
    raw->release_unload_gate();
    unloader.join();
    shutdown_thread.join();

    CHECK(unload_started);
    CHECK(stopping);
    CHECK(unload_result.code == ErrorCode::Internal);
    CHECK(raw->unload_calls() == 2);
    CHECK(!raw->unload_overlap_detected());
    CHECK(runtime.state() == RuntimeState::Stopped);

    const auto events = recorder->snapshot();
    const std::size_t failed_idx = index_of(events, "unload_failed");
    const std::size_t returned_idx = index_of(events, "unload_returned");
    const std::size_t shutdown_idx = index_of(events, "shutdown_returned");
    CHECK(failed_idx < returned_idx);
    CHECK(returned_idx < shutdown_idx);
    CHECK(recorder->count("unload_returned") == 1);
    CHECK(recorder->count("unload_failed") == 1);

    runtime.shutdown();
    CHECK(raw->unload_calls() == 2);
    CHECK(runtime.state() == RuntimeState::Stopped);
}

void test_resource_destruction_cleans_loaded_model() {
    auto tracker = std::make_shared<ResourceTracker>();
    {
        Runtime runtime(std::make_unique<ResourceTrackingEngine>(tracker));
        CHECK(runtime.load_model(make_model()).ok());
        CHECK(tracker->live_models() == 1);
    }
    CHECK(tracker->engines_destroyed() == 1);
    CHECK(tracker->live_models() == 0);
    CHECK(tracker->model_releases() == 1);
    CHECK(tracker->double_releases() == 0);

    const auto events = tracker->events();
    CHECK(index_of(events, "model_released_unload") < index_of(events, "engine_destroyed"));
    CHECK(index_of(events, "model_release_destructor") == events.size());
}

void test_resource_failed_load_cleanup() {
    auto tracker = std::make_shared<ResourceTracker>();
    {
        auto engine = std::make_unique<ResourceTrackingEngine>(tracker);
        engine->set_load_mode(ResourceTrackingEngine::LoadMode::FailAfterPartial);
        Runtime runtime(std::move(engine));
        auto failed = runtime.load_model(make_model());
        CHECK(failed.code == ErrorCode::ModelLoadFailed);
        CHECK(runtime.state() == RuntimeState::Error);
        CHECK(tracker->live_models() == 0);
        CHECK(tracker->partial_resources() == 0);
        CHECK(tracker->partial_cleanups() == 1);
    }
    CHECK(tracker->double_releases() == 0);
    CHECK(tracker->unload_calls() == 0);
    CHECK(tracker->engines_destroyed() == 1);
}

void test_resource_failed_load_exception_cleanup() {
    auto tracker = std::make_shared<ResourceTracker>();
    {
        auto engine = std::make_unique<ResourceTrackingEngine>(tracker);
        engine->set_load_mode(ResourceTrackingEngine::LoadMode::ThrowAfterPartial);
        Runtime runtime(std::move(engine));
        auto failed = runtime.load_model(make_model());
        CHECK(failed.code == ErrorCode::Internal);
        CHECK(runtime.state() == RuntimeState::Error);
        CHECK(tracker->live_models() == 0);
        CHECK(tracker->partial_resources() == 0);
        CHECK(tracker->partial_cleanups() == 1);
    }
    CHECK(tracker->double_releases() == 0);
    CHECK(tracker->unload_calls() == 0);
}

void test_resource_unload_failure_destructor_cleanup_scope() {
    auto tracker = std::make_shared<ResourceTracker>();
    {
        auto engine = std::make_unique<ResourceTrackingEngine>(tracker);
        engine->set_unload_should_fail(true);
        Runtime runtime(std::move(engine));
        CHECK(runtime.load_model(make_model()).ok());
        CHECK(runtime.unload_model().code == ErrorCode::Internal);
        runtime.shutdown();
        runtime.shutdown();
        CHECK(tracker->unload_calls() == 2);
        CHECK(tracker->live_models() == 1);
    }
    CHECK(tracker->live_models() == 0);
    CHECK(tracker->model_releases() == 1);
    CHECK(tracker->double_releases() == 0);
    CHECK(tracker->engines_destroyed() == 1);

    const auto events = tracker->events();
    CHECK(index_of(events, "model_release_destructor") < index_of(events, "engine_destroyed"));
}

} // namespace

int main() {
    test_generate_before_load();
    test_wrong_model_id();
    test_load_unload_and_duplicate_load();
    test_concurrent_generate_busy();
    test_unload_during_generation_busy();
    test_shutdown_during_generation();
    test_shutdown_waits_for_generation_completion();
    test_concurrent_shutdown();
    test_repeated_shutdown();
    test_cancel_during_generation();
    test_generation_failure_and_recovery();
    test_load_failure_partial_cleanup_and_recovery();
    test_load_exception_cleanup_and_retry();
    test_shutdown_after_failed_load_does_not_unload();
    test_unload_failure_retains_tracking_and_retry();
    test_unload_exception_and_shutdown_teardown();
    test_shutdown_after_failed_unload_single_retry();
    test_generate_exception_recovery();
    test_null_engine_behavior();
    test_shutdown_while_load_blocked();
    test_shutdown_while_unload_blocked();
    test_callback_reentrancy_and_lifetime();
    test_shutdown_races_failing_unload();
    test_resource_destruction_cleans_loaded_model();
    test_resource_failed_load_cleanup();
    test_resource_failed_load_exception_cleanup();
    test_resource_unload_failure_destructor_cleanup_scope();

    return edgemind_test::finish("runtime_lifecycle_test");
}

#include "edgemind/llama_cpp_engine.h"
#include "llama_cpp_engine_test_hooks.h"
#include "test_check.h"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace edgemind;

namespace {

struct HookState {
    std::vector<std::string> releases;
    llama_cpp_test::LoadStage throw_stage = llama_cpp_test::LoadStage::BeforeModelLoad;
    bool throw_once = false;
};

HookState* g_hook_state = nullptr;

void load_stage_hook(llama_cpp_test::LoadStage stage) {
    if (g_hook_state && g_hook_state->throw_once && stage == g_hook_state->throw_stage) {
        g_hook_state->throw_once = false;
        throw std::runtime_error("injected load failure");
    }
}

void resource_release_hook(const char* name) {
    if (g_hook_state && name) g_hook_state->releases.push_back(name);
}

void reset_hooks() {
    llama_cpp_test::set_load_stage_hook(nullptr);
    llama_cpp_test::set_resource_release_hook(nullptr);
    llama_cpp_test::set_use_synthetic_resources(false);
    g_hook_state = nullptr;
}

std::string make_temp_file_path(const std::string& tag) {
    return "/tmp/edgemind_" + tag + "_" +
           std::to_string(static_cast<long long>(
               std::chrono::steady_clock::now().time_since_epoch().count())) +
           ".gguf";
}

void write_placeholder_file(const std::string& path) {
    std::ofstream file(path, std::ios::binary);
    CHECK(file.is_open());
    file << "placeholder";
}

GenerationRequest make_request(const std::string& model_id = "model-1") {
    GenerationRequest request;
    request.request_id = "req-1";
    request.model_id = model_id;
    request.messages.push_back({"user", "hello"});
    request.options.max_tokens = 8;
    return request;
}

void test_engine_initial_state() {
    LlamaCppEngine engine;
    CHECK(!engine.is_loaded());
    CHECK(engine.unload_model().code == ErrorCode::NotFound);
    int callbacks = 0;
    auto result = engine.generate(make_request(), [&](const std::string&) { ++callbacks; });
    CHECK(result.code == ErrorCode::NotFound);
    CHECK(callbacks == 0);
    engine.cancel("unknown");
    engine.cancel("");
}

void test_load_validation_failures() {
    LlamaCppEngine engine;

    auto empty = engine.load_model(ModelDescriptor{});
    CHECK(empty.code == ErrorCode::InvalidArgument);

    ModelDescriptor missing_path;
    missing_path.id = "model-1";
    missing_path.local_path = "/tmp/edgemind_definitely_missing_model_file.gguf";
    auto missing = engine.load_model(missing_path);
    CHECK(missing.code == ErrorCode::InvalidArgument);
    CHECK(!engine.is_loaded());
    CHECK(engine.unload_model().code == ErrorCode::NotFound);
}

void test_invalid_gguf_load_failure() {
    const std::string path =
        "/tmp/edgemind_invalid_gguf_" +
        std::to_string(static_cast<long long>(
            std::chrono::steady_clock::now().time_since_epoch().count())) +
        ".gguf";
    {
        std::ofstream file(path, std::ios::binary);
        CHECK(file.is_open());
        file << "this is not a valid gguf file";
    }

    LlamaCppEngine engine;
    ModelDescriptor model;
    model.id = "invalid-model";
    model.local_path = path;
    auto failed = engine.load_model(model);
    CHECK(failed.code == ErrorCode::ModelLoadFailed);
    CHECK(!engine.is_loaded());
    CHECK(engine.unload_model().code == ErrorCode::NotFound);

    std::remove(path.c_str());

    int callbacks = 0;
    auto generate = engine.generate(make_request("invalid-model"),
                                    [&](const std::string&) { ++callbacks; });
    CHECK(generate.code == ErrorCode::NotFound);
    CHECK(callbacks == 0);
}

void test_engine_destruction_without_load() {
    LlamaCppEngine engine;
    engine.cancel("req-1");
    CHECK(!engine.is_loaded());
}

void test_load_exception_before_model_is_retryable() {
    reset_hooks();
    const std::string path = make_temp_file_path("hook_before_model");
    write_placeholder_file(path);

    HookState state;
    state.throw_stage = llama_cpp_test::LoadStage::BeforeModelLoad;
    state.throw_once = true;
    g_hook_state = &state;
    llama_cpp_test::set_load_stage_hook(&load_stage_hook);
    llama_cpp_test::set_resource_release_hook(&resource_release_hook);
    llama_cpp_test::set_use_synthetic_resources(true);

    LlamaCppEngine engine;
    ModelDescriptor model;
    model.id = "synthetic-model";
    model.local_path = path;

    auto failed = engine.load_model(model);
    CHECK(failed.code == ErrorCode::Internal);
    CHECK(!engine.is_loaded());
    CHECK(engine.unload_model().code == ErrorCode::NotFound);
    CHECK(state.releases.empty());

    auto retried = engine.load_model(model);
    CHECK(retried.ok());
    CHECK(engine.is_loaded());
    state.releases.clear();
    CHECK(engine.unload_model().ok());
    CHECK(!engine.is_loaded());
    CHECK(state.releases.size() == 2);
    CHECK(state.releases[0] == "context");
    CHECK(state.releases[1] == "model");

    reset_hooks();
    std::remove(path.c_str());
}

void test_load_exception_after_model_cleans_partial_resources() {
    reset_hooks();
    const std::string path = make_temp_file_path("hook_after_model");
    write_placeholder_file(path);

    HookState state;
    state.throw_stage = llama_cpp_test::LoadStage::AfterModelLoad;
    state.throw_once = true;
    g_hook_state = &state;
    llama_cpp_test::set_load_stage_hook(&load_stage_hook);
    llama_cpp_test::set_resource_release_hook(&resource_release_hook);
    llama_cpp_test::set_use_synthetic_resources(true);

    LlamaCppEngine engine;
    ModelDescriptor model;
    model.id = "synthetic-model";
    model.local_path = path;

    auto failed = engine.load_model(model);
    CHECK(failed.code == ErrorCode::Internal);
    CHECK(!engine.is_loaded());
    CHECK(engine.unload_model().code == ErrorCode::NotFound);
    CHECK(state.releases.size() == 1);
    CHECK(state.releases[0] == "model");

    auto retried = engine.load_model(model);
    CHECK(retried.ok());
    CHECK(engine.is_loaded());
    state.releases.clear();
    CHECK(engine.unload_model().ok());
    CHECK(state.releases.size() == 2);
    CHECK(state.releases[0] == "context");
    CHECK(state.releases[1] == "model");

    reset_hooks();
    std::remove(path.c_str());
}

void test_load_exception_after_context_cleans_partial_resources_in_order() {
    reset_hooks();
    const std::string path = make_temp_file_path("hook_after_context");
    write_placeholder_file(path);

    HookState state;
    state.throw_stage = llama_cpp_test::LoadStage::AfterContextCreate;
    state.throw_once = true;
    g_hook_state = &state;
    llama_cpp_test::set_load_stage_hook(&load_stage_hook);
    llama_cpp_test::set_resource_release_hook(&resource_release_hook);
    llama_cpp_test::set_use_synthetic_resources(true);

    LlamaCppEngine engine;
    ModelDescriptor model;
    model.id = "synthetic-model";
    model.local_path = path;

    auto failed = engine.load_model(model);
    CHECK(failed.code == ErrorCode::Internal);
    CHECK(!engine.is_loaded());
    CHECK(engine.unload_model().code == ErrorCode::NotFound);
    CHECK(state.releases.size() == 2);
    CHECK(state.releases[0] == "context");
    CHECK(state.releases[1] == "model");

    auto retried = engine.load_model(model);
    CHECK(retried.ok());
    CHECK(engine.is_loaded());
    state.releases.clear();
    CHECK(engine.unload_model().ok());
    CHECK(state.releases.size() == 2);
    CHECK(state.releases[0] == "context");
    CHECK(state.releases[1] == "model");

    reset_hooks();
    std::remove(path.c_str());
}

void test_load_exception_before_commit_leaves_engine_unloaded_and_retryable() {
    reset_hooks();
    const std::string path = make_temp_file_path("hook_before_commit");
    write_placeholder_file(path);

    HookState state;
    state.throw_stage = llama_cpp_test::LoadStage::BeforeCommit;
    state.throw_once = true;
    g_hook_state = &state;
    llama_cpp_test::set_load_stage_hook(&load_stage_hook);
    llama_cpp_test::set_resource_release_hook(&resource_release_hook);
    llama_cpp_test::set_use_synthetic_resources(true);

    LlamaCppEngine engine;
    ModelDescriptor model;
    model.id = "synthetic-model";
    model.local_path = path;

    auto failed = engine.load_model(model);
    CHECK(failed.code == ErrorCode::Internal);
    CHECK(!engine.is_loaded());
    CHECK(engine.unload_model().code == ErrorCode::NotFound);
    CHECK(state.releases.size() == 3);
    CHECK(state.releases[0] == "sampler");
    CHECK(state.releases[1] == "context");
    CHECK(state.releases[2] == "model");

    auto retried = engine.load_model(model);
    CHECK(retried.ok());
    CHECK(engine.is_loaded());
    state.releases.clear();
    CHECK(engine.unload_model().ok());
    CHECK(!engine.is_loaded());
    CHECK(state.releases.size() == 2);
    CHECK(state.releases[0] == "context");
    CHECK(state.releases[1] == "model");

    CHECK(engine.load_model(model).ok());
    CHECK(engine.is_loaded());
    CHECK(engine.load_model(model).code == ErrorCode::Busy);
    state.releases.clear();
    CHECK(engine.unload_model().ok());

    reset_hooks();
    std::remove(path.c_str());
}

} // namespace

int main() {
    test_engine_initial_state();
    test_load_validation_failures();
    test_invalid_gguf_load_failure();
    test_engine_destruction_without_load();
    test_load_exception_before_model_is_retryable();
    test_load_exception_after_model_cleans_partial_resources();
    test_load_exception_after_context_cleans_partial_resources_in_order();
    test_load_exception_before_commit_leaves_engine_unloaded_and_retryable();
    return edgemind_test::finish("llama_cpp_engine_unit_test");
}

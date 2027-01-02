#include "edgemind/runtime.h"
#include "test_check.h"
#include <memory>

class MockEngine final : public edgemind::IInferenceEngine {
public:
    edgemind::Status load_model(const edgemind::ModelDescriptor&) override {
        loaded = true; return edgemind::Status::success();
    }
    edgemind::Status unload_model() override {
        loaded = false; return edgemind::Status::success();
    }
    bool is_loaded() const noexcept override { return loaded; }
    edgemind::Status generate(const edgemind::GenerationRequest&,
                              const edgemind::TokenCallback& cb) override {
        if (cb) cb("mock");
        return edgemind::Status::success();
    }
    void cancel(const std::string&) noexcept override {}
    bool loaded{false};
};

void test_runtime_contract() {
    auto engine = std::make_unique<MockEngine>();
    edgemind::Runtime runtime(std::move(engine));

    edgemind::GenerationRequest request;
    request.request_id = "req-1";
    request.model_id = "model-1";
    request.messages.push_back({"user", "hello"});

    auto before_load = runtime.generate(request, [](const std::string&) {});
    CHECK(before_load.code == edgemind::ErrorCode::NotFound);

    edgemind::ModelDescriptor model;
    model.id = "model-1";
    model.local_path = "/tmp/mock.gguf";
    CHECK(runtime.load_model(model).ok());

    std::string output;
    auto generated = runtime.generate(request, [&](const std::string& delta) { output += delta; });
    CHECK(generated.ok());
    CHECK(output == "mock");

    CHECK(runtime.unload_model().ok());
    runtime.shutdown();
    CHECK(runtime.state() == edgemind::RuntimeState::Stopped);
}

int main() {
    test_runtime_contract();
    return edgemind_test::finish("runtime_contract_test");
}

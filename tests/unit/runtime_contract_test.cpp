#include "edgemind/runtime.h"
#include <cassert>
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

int main() {
    auto engine = std::make_unique<MockEngine>();
    edgemind::Runtime runtime(std::move(engine));

    edgemind::GenerationRequest request;
    request.request_id = "req-1";
    request.model_id = "model-1";
    request.messages.push_back({"user", "hello"});

    auto before_load = runtime.generate(request, [](const std::string&) {});
    assert(before_load.code == edgemind::ErrorCode::NotFound);

    edgemind::ModelDescriptor model;
    model.id = "model-1";
    model.local_path = "/tmp/mock.gguf";
    assert(runtime.load_model(model).ok());

    std::string output;
    auto generated = runtime.generate(request, [&](const std::string& delta) { output += delta; });
    assert(generated.ok());
    assert(output == "mock");

    assert(runtime.unload_model().ok());
    runtime.shutdown();
    assert(runtime.state() == edgemind::RuntimeState::Stopped);
    return 0;
}

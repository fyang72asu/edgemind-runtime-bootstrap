#pragma once
#include "edgemind/types.h"
#include <functional>
#include <string>

namespace edgemind {

using TokenCallback = std::function<void(const std::string&)>;

class IInferenceEngine {
public:
    virtual ~IInferenceEngine() = default;
    virtual Status load_model(const ModelDescriptor& model) = 0;
    virtual Status unload_model() = 0;
    virtual bool is_loaded() const noexcept = 0;
    virtual Status generate(const GenerationRequest& request,
                            const TokenCallback& on_delta) = 0;
    virtual void cancel(const std::string& request_id) noexcept = 0;
};

} // namespace edgemind

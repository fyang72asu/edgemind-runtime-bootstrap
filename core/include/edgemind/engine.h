#pragma once
#include "edgemind/types.h"
#include <functional>
#include <string>

namespace edgemind {

using TokenCallback = std::function<void(const std::string&)>;

class IInferenceEngine {
public:
    // Must release any remaining model resources, including after failed load/unload.
    virtual ~IInferenceEngine() = default;

    // Transactional failure contract: on failure or exception, partially acquired
    // model resources must be released before returning/throwing, and the engine
    // must remain in a well-defined unloaded state (is_loaded() == false).
    virtual Status load_model(const ModelDescriptor& model) = 0;

    // Failure contract: on failure or exception, the loaded model must remain
    // intact and tracked as loaded; retrying unload_model() must be safe.
    virtual Status unload_model() = 0;
    virtual bool is_loaded() const noexcept = 0;
    virtual Status generate(const GenerationRequest& request,
                            const TokenCallback& on_delta) = 0;
    virtual void cancel(const std::string& request_id) noexcept = 0;
};

} // namespace edgemind

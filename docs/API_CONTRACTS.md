# API and C++ contracts — bootstrap

## 1. C++ public contract

Initial types are intentionally small. They will evolve through ADRs.

```cpp
namespace edgemind {

enum class ErrorCode {
    Ok, InvalidArgument, NotFound, Unsupported, Busy,
    ModelLoadFailed, InferenceFailed, Cancelled, Internal
};

struct Status {
    ErrorCode code{ErrorCode::Ok};
    std::string message;
    bool ok() const noexcept { return code == ErrorCode::Ok; }
};

struct ModelDescriptor {
    std::string id;
    std::string display_name;
    std::string format;       // "gguf" in bootstrap
    std::string local_path;
    std::string architecture; // may be empty/unknown
    std::string quantization; // may be empty/unknown
    std::uint64_t context_length{0}; // 0 means unknown
    std::string sha256;       // optional
};

struct ChatMessage {
    std::string role; // system, user, assistant, tool
    std::string content;
};

struct GenerationOptions {
    std::uint32_t max_tokens{256};
    double temperature{0.7};
    double top_p{0.9};
};

struct GenerationRequest {
    std::string request_id;
    std::string model_id;
    std::vector<ChatMessage> messages;
    GenerationOptions options;
};

using TokenCallback = std::function<void(const std::string& delta)>;

class IInferenceEngine {
public:
    virtual ~IInferenceEngine() = default;
    virtual Status load_model(const ModelDescriptor&) = 0;
    virtual Status unload_model() = 0;
    virtual bool is_loaded() const noexcept = 0;
    virtual Status generate(const GenerationRequest&, TokenCallback) = 0;
    virtual void cancel(const std::string& request_id) noexcept = 0;
};

} // namespace edgemind
```

## 2. C++ bootstrap header

The canonical header is `core/include/edgemind/types.h` and `engine.h`.
Do not paste the sketch above as a second competing definition.

## 3. HTTP contract

### GET /health
200:
```json
{"status":"ok","version":"0.1.0"}
```

### GET /v1/models
200:
```json
{
  "object": "list",
  "data": [
    {"id":"local-model-id","object":"model","owned_by":"local"}
  ]
}
```

### POST /v1/chat/completions
Request (supported subset):
```json
{
  "model": "local-model-id",
  "messages": [{"role":"user","content":"Hello"}],
  "stream": false,
  "max_tokens": 128,
  "temperature": 0.7,
  "top_p": 0.9
}
```

Non-stream response uses OpenAI-style `id`, `object`, `created`, `model`, `choices`, `usage`.
Streaming response uses `text/event-stream`, `data: { ... }` chunks and final `data: [DONE]`.

Unsupported request fields must be ignored only when safe and documented; otherwise return a structured 400 error.
Do not claim full OpenAI API compatibility. Publish a compatibility matrix.

## 4. Threading contract
`generate` is synchronous at the engine boundary for the initial host implementation; platform adapters must dispatch it to a worker thread.
A future async engine API requires a separate ADR. Callback must not be retained after `generate` returns.
Cancellation is best-effort and must be documented per backend.

## 5. Tool calling
Tool calling is not part of the first HTTP implementation.
When added, use a registered tool allowlist and schema validation. Never execute arbitrary shell commands from model output.

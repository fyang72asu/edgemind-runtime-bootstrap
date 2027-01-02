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

## 4. Runtime lifecycle and threading contract
See ADR-0006 for the full state machine and synchronization rules.

### Runtime lifecycle (`Runtime`)
- States: `Created`, `Ready`, `ModelLoaded`, `Busy`, `Stopping`, `Stopped`, `Error`.
- `load_model`: allowed from `Created`, `Ready`, `Error`; returns `Busy` when a model is already loaded, while generating, or while stopping/stopped. Success → `ModelLoaded` (loaded model ID recorded); failure/exception → `Error` (`Internal` for exceptions) with no model tracked as loaded. Retry from `Error` is allowed.
- `unload_model`: requires a loaded model (`ModelLoaded`, or `Error` with a model still tracked after a failed unload), otherwise `NotFound`; returns `Busy` during generation, another model operation, or shutdown. Success → `Ready` (tracking cleared); failure/exception → `Error` (`Internal` for exceptions) while retaining loaded-model tracking; retry `unload_model` is allowed and safe.
- `generate`: requires `ModelLoaded`; no loaded model or mismatched `request.model_id` → `NotFound`; missing `request_id`/`model_id`/`messages` → `InvalidArgument`; concurrent generation or stopping → `Busy`. While generating the state is `Busy`. Success, `Cancelled`, and engine errors (including exceptions) return to `ModelLoaded`.
- `cancel(request_id)`: no-op unless it matches the active request; forwarded to the engine outside the Runtime lock; best-effort. `Cancelled` is reported only if the engine's `generate` returns `Cancelled`.
- `shutdown`: enters `Stopping`, requests cancellation of the active request, waits for active generation/model operations to finish, makes at most one final unload attempt if a model is tracked as loaded, then enters `Stopped` regardless of the unload result. Tracking is cleared and the engine destructor performs final resource cleanup. Repeated and concurrent calls are safe and do not retry unload. Destruction performs `shutdown` before releasing the engine.
- `state()` returns the current state under the Runtime lock.

### Concurrency and callbacks
- One `generate` at a time per Runtime; concurrent calls receive `Busy` immediately (no queueing).
- Model unloading is rejected while generation is active; shutdown cancels and waits instead.
- Runtime never holds its internal lock while invoking engine methods or token callbacks.
- `generate` is synchronous at the engine boundary for the initial host implementation; platform adapters must dispatch it to a worker thread. A future async engine API requires a separate ADR.
- Callback runs on the generating thread while Runtime is `Busy`. The callback must not be retained or invoked after `generate` returns.
- Callbacks may call `state()`, `cancel()`, `unload_model()` (`Busy`), and `shutdown()`. A `shutdown()` call from the Runtime's own callback requests cancellation and returns without blocking; the generation completion path finalizes shutdown and transitions to `Stopped`.
- Engine contracts (ADR-0007): `load_model` is transactional on failure/exception (releases partial resources, leaves engine unloaded); `unload_model` failure/exception leaves the loaded model intact and retry-safe; `cancel()` must be callable from another thread while `generate()` runs; token callbacks must not be called after `generate()` returns; engine destruction releases any remaining resources.
- `LlamaCppEngine` adapter (ADR-0008): load validates non-empty ID/path and readable file (`InvalidArgument`), invalid GGUF/context/sampler failure returns `ModelLoadFailed` with partial resources freed; unload frees context then model and repeated unload returns `NotFound`; generate validates request fields/options and context fit (`InvalidArgument`), model mismatch/unloaded returns `NotFound`, decode/sampler failures map to `InferenceFailed`/`Internal`, cancellation returns `Cancelled`; token callbacks run synchronously inside `generate` on the calling thread with no engine mutex held and must not be retained; `cancel` is thread-safe and only matches the active request ID; prompt is message contents joined by newlines (no chat template).
- Callers must not invoke Runtime members concurrently with Runtime destruction; destruction blocks until active generation/model operations complete.
- Cancellation is best-effort and must be documented per backend.

## 5. Tool calling
Tool calling is not part of the first HTTP implementation.
When added, use a registered tool allowlist and schema validation. Never execute arbitrary shell commands from model output.

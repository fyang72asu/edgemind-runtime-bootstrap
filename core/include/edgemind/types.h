#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace edgemind {

enum class ErrorCode {
    Ok, InvalidArgument, NotFound, Unsupported, Busy,
    ModelLoadFailed, InferenceFailed, Cancelled, Internal
};

struct Status {
    ErrorCode code{ErrorCode::Ok};
    std::string message;
    bool ok() const noexcept { return code == ErrorCode::Ok; }
    static Status success() { return {}; }
};

struct ModelDescriptor {
    std::string id;
    std::string display_name;
    std::string format{"gguf"};
    std::string local_path;
    std::string architecture;
    std::string quantization;
    std::uint64_t context_length{0};
    std::string sha256;
};

struct ChatMessage {
    std::string role;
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

} // namespace edgemind

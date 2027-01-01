#pragma once

namespace edgemind {
namespace llama_cpp_test {

enum class LoadStage : int {
    BeforeModelLoad = 1,
    AfterModelLoad = 2,
    AfterContextCreate = 3,
    AfterSamplerProbe = 4,
    BeforeCommit = 5,
};

using LoadStageHook = void (*)(LoadStage stage);
using ResourceReleaseHook = void (*)(const char* resource_name);

void set_load_stage_hook(LoadStageHook hook);
void set_resource_release_hook(ResourceReleaseHook hook);
void set_use_synthetic_resources(bool enabled);

} // namespace llama_cpp_test
} // namespace edgemind

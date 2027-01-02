# Third-party notices

This file must be updated before each release.

| Dependency | Version / commit | License | Source | Local modifications |
|---|---|---|---|---|
| llama.cpp | `v1.3.0` (commit `f1abd29bce8675f9c57a8d970e8a520b37f87b2a`) | MIT | https://github.com/ggml-org/llama.cpp | None |

The optional adapter fetches llama.cpp at configure time; it is not vendored in this repository.
Integration test model `stories260K.gguf` (ggml-org CI test models; TinyStories upstream model card states MIT) is not committed or redistributed by this repository.

Do not infer model licenses from the inference engine license.

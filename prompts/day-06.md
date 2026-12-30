# Day 6 Agent Prompt — API contract and host service skeleton

Goal:
Create the first host-side API contract and a minimal service skeleton.

Tasks:
1. Read `docs/API_CONTRACTS.md`.
2. Implement GET /health and GET /v1/models first.
3. Add POST /v1/chat/completions only if request parsing, error mapping and streaming can be tested.
4. Define the supported request/response subset and publish a compatibility matrix.
5. Add JSON schema or equivalent contract tests.
6. Bind to 127.0.0.1 by default.
7. Do not add authentication bypasses, remote bind defaults or automatic cloud fallback.
8. Do not log prompts or API keys by default.

Acceptance:
- endpoints return documented structures;
- invalid requests return structured errors;
- service tests run in CI;
- unsupported OpenAI features are clearly documented.

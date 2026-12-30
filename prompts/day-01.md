# Day 1 Agent Prompt — Repository and product baseline

You are the repository bootstrap agent for EdgeMind Runtime v2.0.

Read `AGENTS.md`, `docs/PRD.md`, `docs/ARCHITECTURE.md` and all ADRs first.

Goal:
Create a clean, reviewable repository baseline without implementing inference.

Tasks:
1. Inspect the existing repository and report whether it is empty or contains user work.
2. If empty, initialize the directory structure from the approved architecture.
3. Add/validate README, PRD, architecture, ADRs, AGENTS.md, issue and PR templates.
4. Make the platform matrix explicitly include macOS arm64 and macOS x86_64 as separate supported host targets; add `docs/PLATFORM_SUPPORT.md` and ADR-0005.
5. Add `.gitignore` for build directories, IDE files, model weights, credentials and signing files.
6. Add a dependency/license inventory template.
7. Do not add llama.cpp source yet.
8. Do not create credentials, GitHub repository or remote unless the human explicitly authorizes it.

Acceptance:
- docs are internally consistent;
- core/platform boundary is explicit;
- no binary model files or secrets;
- report exact files changed and unresolved decisions.

Return a concise implementation report and suggested commit message. Do not commit unless asked.

# AI Coding Agent Workflow

## Tool responsibilities

Use the tools as a coordinated team, not as concurrent editors of the same files. Product capabilities and command syntax vary by product/version; verify each installed agent's actual capabilities before assigning tool-specific automation.

| Tool | Primary responsibility | Allowed work in the first sprint |
|---|---|---|
| Kimi Code | Planning, technical research, design critique and independent review | Analyze requirements, propose plans, review diffs, identify missing tests; do not directly edit files assigned to another agent |
| OpenCode | Primary repository implementation agent | Own the active implementation branch, edit code/docs, run builds/tests and produce implementation reports |
| Ecocode | Secondary implementation or verification agent | Take isolated tasks (documentation audit, test-case proposal, issue triage) or a separate branch; verify its exact product identity/features and permissions first |

## Single-writer rule

1. One agent owns a branch and a given file set at a time.
2. Do not ask multiple agents to edit `core/include/`, CMake files, API contracts or the same platform bridge concurrently.
3. Use Kimi Code as a reviewer/planner while OpenCode is the implementation owner.
4. Ecocode may work on a separate, non-overlapping task or review the resulting diff. Merge only after human review and CI.
5. Every task starts from `AGENTS.md` and the relevant PRD/ADR. The agent must report assumptions, changed files, commands, test output and untested platform behavior.

## Suggested daily allocation

- Day 1: Kimi Code critiques scope; OpenCode initializes docs/repository; Ecocode checks documentation consistency on a read-only copy.
- Day 2: OpenCode implements the C++ core; Kimi Code reviews lifecycle/API design; Ecocode proposes edge-case tests without editing the same files.
- Day 3: OpenCode owns the HarmonyOS NAPI spike; Kimi Code reviews NAPI threading/lifecycle assumptions.
- Day 4: OpenCode owns Android JNI spike; Kimi Code reviews bridge lifecycle and ABI notes.
- Day 5: OpenCode integrates the pinned inference dependency; Kimi Code audits licensing and dual-architecture build plan.
- Day 6: OpenCode implements API skeleton; Ecocode can independently draft contract tests in a separate branch.
- Day 7: Kimi Code performs skeptical architecture review; OpenCode fixes only approved issues; Ecocode checks docs/test evidence.

## Human approval gates

Human approval is required before changing public interfaces, selecting/updating inference dependencies, changing licensing, adding network behavior, adding tool execution, or claiming a platform is supported. Never paste API keys, signing secrets or private model data into agent prompts.

# Day 7 Agent Prompt — Architecture review and sprint gate

Act as a skeptical principal engineer and release reviewer.

Read all project docs, ADRs, CI results and the current git diff.

Tasks:
1. Identify architecture drift and platform leakage.
2. Review C++ lifecycle, thread safety, cancellation and shutdown.
3. Review HarmonyOS NAPI and Android JNI lifecycle assumptions.
4. Review third-party licenses and model licensing records.
5. Review API compatibility claims and local-first network policy.
6. Produce a risk register with severity, evidence and mitigation.
7. Produce a two-week backlog ranked by dependency, not by excitement.
8. Separate verified facts from assumptions and untested claims.

Do not modify files. Do not mark any platform as supported without real-device evidence.
Return a go/no-go recommendation for the next sprint with specific blocking issues.

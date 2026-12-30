# Dependency and License Inventory (Template)

Status: Template — fill in before each dependency is added and before every release.
This inventory covers build, runtime, and test dependencies. Model weights are tracked separately.

## Summary

| Dependency | Role | Version / pin | License | Platforms | Redistribution | Owner | Notes |
|---|---|---|---|---|---|---|---|
| _none yet_ | | | | | | | |

## Entry template

```text
Dependency:
  Role:                (build / runtime / test / tooling)
  Version or commit:   (pinned tag or immutable hash; never a moving branch)
  Source URL:
  License:             (SPDX identifier + license text location)
  Platforms validated: (macOS arm64 / macOS x86_64 / Android arm64-v8a / HarmonyOS NEXT / Linux x86_64 / Linux arm64)
  Redistribution:      (bundled / dynamic / fetched at build time)
  Local patches:       (none, or description + tracking file)
  Security review:     (known advisories, last check date)
  Owner / reviewed-by:
  Date recorded:
```

## Rules

1. Every new dependency requires an entry before merge.
2. Record exact versions or commit hashes; verify licenses from upstream source, not from memory.
3. Update `THIRD_PARTY_NOTICES.md` when a dependency is redistributed.
4. Do not infer model licenses from the inference engine license; record model licenses separately.
5. Verify build and runtime compatibility per platform and architecture (see `docs/PLATFORM_SUPPORT.md`).

## Open items

- llama.cpp: pin version, source URL and license before integration (Day 5).
- Record platform coverage evidence for every dependency claim.

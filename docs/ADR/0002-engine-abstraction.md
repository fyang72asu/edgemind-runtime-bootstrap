# ADR-0002: Engine-neutral inference interface

- Status: Accepted
- Date: 2026-12-30

## Context
llama.cpp is the first engine, but future engines may include MNN or MLC.

## Decision
Define `IInferenceEngine` in core. The public interface uses EdgeMind-owned types only.
Implement llama.cpp behind an adapter. Do not add MNN/MLC implementation in bootstrap.

## Consequences
- applications remain engine-neutral;
- adapter work and capability negotiation are required;
- abstractions must remain small and reflect real engine capabilities.

## Rejected alternatives
- expose llama.cpp types publicly: creates lock-in;
- implement multiple engines immediately: multiplies testing and packaging cost for a solo maintainer.

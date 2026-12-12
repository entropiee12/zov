---
name: zov-performance
description: Measure or investigate ZOV compile-time, memory, generated-code, or runtime performance using reproducible workloads and evidence.
---

# ZOV performance evaluation

1. Read repository guidance and locate existing benchmarks, fixtures, compiler flags, and supported measurement procedures.
2. State one measurable question and establish a baseline before changing code. Use the same revision, machine, workload, inputs, flags, and measurement method for comparisons.
3. Repeat measurements enough to identify noise. Record raw results and environment; separate startup, compilation, generated-code size, runtime, and memory where relevant.
4. Profile or inspect the relevant path, then make only a scoped change supported by the evidence. Preserve correctness, portability tiers, and maintainability.
5. Rerun correctness/regression tests and the same benchmark. Report the baseline, revised results, variability, exact commands, environment, and tradeoffs.

Do not claim a speedup from incomparable workloads or one noisy run. Do not optimize speculatively or sacrifice compatibility for an unmeasured gain.

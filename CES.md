# Zov Compiler Engineering Standards

**Revision 1.0** | **Owner: @entropiee12** | **Tracking: ENT-111**

These rules govern the first-party compiler, integrated package manager, native
backend, bootstrap, build and release infrastructure. They also protect the
compiler's interfaces to the runtime, standard library and official tooling.
MUST and MUST NOT are requirements. SHOULD requires a reason when deviating.
The implementation status and current portability gaps are recorded in the
[dependency inventory](docs/ces-dependencies.md).

## Protected baseline

| Rule | Requirement |
| --- | --- |
| CES-001 | Preserve the strict ISO C99 compiler core, C-only bootstrap, C99 backend, and unified compiler/package-manager binary. The regular build and compiler operation MUST work on the CPU alone. Preserve supported targets and documented CLI, output, and compatibility contracts. |
| CES-002 | First-party general-purpose compiler implementation MUST use C99 or an explicitly approved ISO C++ component. Zov is permitted for first-party tooling, standard library and self-hosting. Rust, Cargo, Rust-to-C translation, and new general-purpose implementation languages require a CES amendment. |
| CES-003 | Assembly MUST address a specific ISA, ABI, entry point, hardware interface, or measured performance need. Keep it behind a narrow interface, document its target and provide a portable alternative where feasible. |
| CES-004 | GLSL, HLSL, Metal Shading Language, CUDA C++, OpenCL C and SPIR-V may be used for optional GPU compute after RFC approval. Vulkan is the initial research direction. CPU-only builds and operation MUST remain available with zero GPU dependencies. |
| CES-005 | Python, POSIX sh and PowerShell may support development, validation, build and install orchestration. An ordinary compiler build MUST work without Python. Existing editor, documentation and platform host adapters may use their host languages within a documented boundary. |
| CES-006 | Preserve the [component license boundaries](LICENSING.md) and upstream notices, including the notices for TinyCC shipped with distributions. First-party rules apply within first-party scope. Audit third-party updates against their own build and licensing requirements. |
| CES-007 | Keep the [dependency inventory](docs/ces-dependencies.md) current. Additions, replacements and removals of protected dependencies require maintainer review. Record the revision or version policy, purpose, alternatives, license, platform effects, security and maintenance ownership, and exit strategy. |
| CES-008 | Run the documented checks and record the command, commit, target, outcome and gaps. Use comparable workloads and reproducible measurements for performance claims. Keep changes focused, cover regressions, and disclose material AI assistance and human verification in the PR. |
| CES-009 | The integration branch is designated `stable` after the approved cutover. Keep it protected and land reviewed topic PRs. Use `feat/*`, `fix/*`, `refactor/*`, `exp/*` or `release/*`. The live compiler integration branch during migration is `master`. The branch name describes its role. See the [release-readiness gates](docs/production-readiness.md) for production claims. |
| CES-010 | Create the `experimental` branch only after the [Zov Experimental project](https://linear.app/entropiee/project/zov-experimental-1cc9b730b30b) readiness gates are met. Keep isolated experiments there and promote individually reviewed changes. Wholesale experimental merges into the integration branch are prohibited. |

Before creating the experimental branch, the maintainer records the project's
readiness decision. The record identifies the reproducible CPU-only baseline,
the CI and branch protections for isolated work, and the RFC, benchmark and
promotion procedure that will govern the experiments.

## Portability

| Rule | Requirement |
| --- | --- |
| CES-012 | First-party portable build rules MUST use POSIX.1-2017 make syntax and run with GNU and BSD make. Isolate upstream build requirements and preserve supported Windows tooling. |
| CES-013 | First-party portable recipes and shell scripts MUST use POSIX.1-2017 sh syntax and utilities. Document platform-specific test, release and installer utilities. Keep Windows PowerShell and MSYS2 workflows supported. |
| CES-014 | Applicable POSIX host translation units MUST define `_POSIX_C_SOURCE` as `200809L` before the first header, including project headers. Guard platform-specific APIs and feature macros appropriately. An approved build-flag equivalent must be documented and checked. Keep feature macros out of public headers. Pure ISO C99, freestanding and vendor paths keep their own declared environments. Use strict C99 diagnostics and actual platform builds to validate portability. |
| CES-015 | Keep waivers narrow and versioned. Each entry MUST identify the rule, exact scope, rationale, approval reference and review or removal condition. Report-only migration findings are work items. The maintainer approves enforceable checks after the baseline and fixtures pass. |

During the migration tracked in ENT-111, the pre-existing GNU-specific first-party
rules in the root Makefile and the FreeBSD CI invocation are the CES-012
transition scope. New and modified portable build rules must follow CES-012.
This transition ends when the portable Makefile passes GNU and BSD make builds
and the FreeBSD job uses its base make for first-party rules. Upstream TinyCC is
tracked separately in the inventory.

## Review and approval

| Change | Required record |
| --- | --- |
| Standard PR | Explain scope, compatibility and verification in the PR. Link the issue when available. |
| Dependency review | Link the inventory delta and maintainer decision. Assess supply chain, supported targets, and a removal path. |
| Experimental or architectural RFC | Link an accepted RFC before landing the experiment. Include interface, alternatives, scope, test and benchmark plans, promotion criteria and exit strategy. |
| Foundational CES amendment | Update the affected rules and revision history in a dedicated PR. Record an explicit maintainer decision for changes to the protected baseline, licensing, supported platforms and language policy. |

The maintainer owns policy interpretation, amendments, exceptions and official
release approval. Link approval in the PR before landing a change that requires
it. Follow [contribution and release procedures](CONTRIBUTING.md).

## Deferred research and promotion

Before a C++ experiment, compare C++11, 14, 17, 20 and 23 against actual target
toolchains, minimum features, library/runtime and binary dependencies, and build
burden. Evaluate newer standards if a concrete need warrants it. C++17 is a
candidate. Start by auditing the actual compiler arena API in `include/common.h`
and its callers, keeping generated-program memory separate. Isolate any approved
arena, symbol table, IR, optimizer, allocator, scheduler or parallelism
experiment behind a C-compatible API with explicit ownership. C++ exceptions
must stay within that implementation.

Temporary duplicate implementations may be used for a bounded comparison. Retire
the losing implementation. A promotion requiring C++ for the normal build
requires a CES amendment. Use shared tests and workloads with equivalent
algorithms and optimization settings. Measure compile latency, memory, build
time, compiler size, generated performance and size, portability and maintenance
cost. Include GPU startup and transfer costs where applicable. Require correctness
and supported-target evidence before promotion.

## Revision history

| Revision | Change |
| --- | --- |
| 1.0 | Initial compiler policy and standards proposed in ENT-111. |

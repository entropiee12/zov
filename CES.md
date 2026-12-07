# Zov Compiler Engineering Standards

**Revision 1.1** | **Owner: @entropiee12** | **Tracking: ENT-111**

These rules govern the first-party compiler, integrated package manager, native
backend, bootstrap, build and release infrastructure. They also protect the
compiler's interfaces to the runtime, standard library and official tooling.
MUST and MUST NOT are requirements. SHOULD requires a reason when deviating.
The implementation status and current portability gaps are recorded in the
[dependency inventory](docs/ces-dependencies.md).

## Protected baseline

| Rule | Requirement |
| --- | --- |
| CES-001 | Preserve the ISO C99 portable compiler core, C-only bootstrap, C99 backend, and unified compiler/package-manager binary. The regular build and compiler operation MUST work on the CPU alone. Preserve supported targets and documented CLI, output, and compatibility contracts. |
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

Portability is an architectural property, not a ban on platform capabilities.
Prefer ISO C99 for portable compiler components and standardized interfaces
when they provide equivalent functionality. Use POSIX where it fits the host
adapter, and use native APIs when they provide justified functionality or
performance. Keep platform details behind documented interfaces. Do not add
dependencies or complexity solely to satisfy a portability label, or give up
meaningful functionality solely to avoid a native interface.

The version-controlled [portability classification](tools/portability.json)
maps first-party compiler and build components to one tier. It classifies
existing responsibilities; it does not require a directory reorganization.
Each in-scope component MUST have exactly one classification. Changes to the
map are CES amendments and require a maintainer-reviewed decision recorded in
the PR. Classification changes cannot waive a tier's requirements.

| Tier | Scope and requirements |
| --- | --- |
| 1 — Portable ISO C99 | Lexer, parser, semantic analysis, IR, portable optimizations, diagnostics, data structures and portable compiler logic. MUST remain strict ISO C99, avoid direct OS dependencies, and use documented host interfaces. Pure ISO C99 translation units MUST NOT require POSIX feature-test macros. Checks MUST be deterministic. |
| 2 — POSIX portability | Portable Unix host adapters, portable shell, build rules and POSIX filesystem/process implementations. SHOULD target POSIX.1-2017 for broad compatibility. Portable make and sh SHOULD be used where practical. Applicable C translation units MUST use the appropriate feature-test macros before headers. Newer standardized interfaces are allowed with suitable compatibility support. POSIX checks apply only to components assigned this tier. |
| 3 — Platform-native | Windows, Linux, macOS and BSD APIs; architecture-specific assembly; native code generation; executable-memory management; and native security/performance mechanisms. These are legitimate implementations, not violations or temporary waivers. The implementation MUST stay behind a documented boundary, use appropriate compile-time/runtime capability checks, and be validated on its supported target. Provide fallbacks when required by supported-platform guarantees. |
| 4 — Experimental | GPU compilation (including Vulkan, Metal and CUDA), experimental architectures, optimization systems and compilation mechanisms. Keep these implementations identifiable and isolated, opt-in when appropriate, and free of mandatory dependencies in the standard bootstrap. Stable behavior MUST remain intact when disabled. Define independent validation requirements. |

| Rule | Requirement |
| --- | --- |
| CES-011 | Use the four portability tiers as scope boundaries. Platform APIs, dependencies and language/toolchain extensions require a concrete capability, compatibility, maintainability or performance rationale; a documented interface and detection/fallback plan; and validation appropriate to the supported platforms. Avoid unnecessary abstraction layers and dependencies. |
| CES-012 | Tier 2 portable build rules SHOULD use POSIX.1-2017 make syntax and run with supported GNU and BSD make implementations. Preserve the portable bootstrap and isolate upstream build requirements. Native build paths may use host-specific mechanisms behind the Tier 3 boundary. |
| CES-013 | Tier 2 portable recipes and shell scripts MUST use POSIX.1-2017 sh syntax and utilities. Platform-specific test, release and installer tools are allowed in their declared native scope. Preserve supported Windows PowerShell and MSYS2 workflows. |
| CES-014 | Apply POSIX API and feature-test macro requirements only to classified Tier 2 C translation units. Define the needed feature macros before all headers, including project headers; do not put them in public headers. A verified build-flag equivalent is permitted. Tier 1 follows strict ISO C99 without requiring POSIX macros. Tier 3 follows its target API requirements and MUST NOT fail merely for using a non-POSIX API. |
| CES-015 | A waiver is a temporary, narrow exception to an applicable tier requirement, not a component classification. Each waiver MUST identify the rule, exact path, rationale, maintainer approval reference and review or removal condition. Native and experimental classifications are not waivers. Only the maintainer may approve waivers and CES amendments. |
| CES-016 | The classification checker MUST reject unclassified or multiply classified in-scope components, validate Tier 1 ISO C99 boundaries and prevent direct native dependencies from leaking into portable components. The POSIX checker MUST inspect Tier 2 only. Deterministic applicable violations and checker execution failures block readiness and CI; architectural questions remain manual review findings. Classification changes require an amendment record and maintainer review. |
| CES-017 | Tier 4 work MUST be explicitly identifiable, independently validated and unable to add mandatory dependencies or change stable behavior when disabled. Promotion to a stable tier requires an architecture review, supported-target evidence and required CES amendments. |

Upstream TinyCC and generated code are classified separately from first-party
components and retain their own build, licensing and source-language boundaries.
The standard bootstrap MUST NOT acquire a mandatory GPU, C++ or other new
language toolchain as a side effect of optional Tier 3 or Tier 4 work.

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
| 1.1 | Establish portability-first policy, four scoped tiers and blocking classified checks. |

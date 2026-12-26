# Compiler portability boundaries

`tools/portability.json` is the version-controlled inventory used by the CES
checkers. It assigns implementation files without requiring a directory move.
The inventory covers the compiler's C translation units and headers, C runtime
headers/examples, and first-party make and shell build/test scripts, including
the module fragments under `tools/modules/`. Zov
standard-library sources, generated code, vendor sources, Python development
tools, release metadata and workflow YAML retain their separately documented
language, licensing and host responsibilities; they are not silently exempted
from their own checks.

## Current boundaries

| Tier | Current responsibilities | Boundary |
| --- | --- | --- |
| 1 — ISO C99 | Front-end, semantic analysis, IR, portable lowering/optimization, code generation, diagnostics, shared data structures, runtime C interface | These files contain compiler logic that can be expressed without an OS API. Generated C and the ordinary bootstrap remain strict C99. |
| 2 — POSIX | Unix process, file-system and host integration in `cimport.c`, `diag.c`, `driver.c`, `main.c`, `modules.c` and the package-manager host adapters listed in `tools/portability.json`; portable make, per-module compiler inventories, sh, test and packaging orchestration | POSIX host behavior remains in host adapters. `_POSIX_C_SOURCE` is required in applicable C files; headers expose interfaces and never declare the feature environment. |
| 3 — Native | `platform.c` and `platform.h`; native backend modules and ISA-specific backend interfaces; Windows PowerShell installation/check helpers | `platform.h` exposes compiler host operations and `platform.c` provides OS-specific implementations. `native_ir` and `native_lower` remain portable; target encoders, object formats and executable-memory/debug support stay in native backend modules. |
| 4 — Experimental | No experimental implementation is currently classified in the stable checkout | Future GPU or architecture experiments belong under an explicit experimental marker, require opt-in as appropriate, and cannot add bootstrap dependencies. |

The Tier 1 checker blocks configured OS headers and APIs and rejects missing,
overlapping or stale classifications. Cross-tier references that need human
architectural judgment are reported for review. The POSIX checker runs only on
Tier 2. Tier 3 is not required to use POSIX interfaces; implementations still
need guarded target detection, supported-platform builds and fallbacks where
the support promise requires them.

Changing the inventory, policy or enforcement code requires a PR description
with `CES-Review: amendment <link>` and maintainer review. That record cannot
turn a failed tier requirement into a pass; actual temporary exceptions use a
separate narrow waiver with a removal condition.

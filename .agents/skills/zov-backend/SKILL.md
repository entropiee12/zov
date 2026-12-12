---
name: zov-backend
description: Implement or review ZOV compiler backend work involving C99 generation, native targets, target boundaries, and backend regression tests.
---

# ZOV backend workflow

1. Read `AGENTS.md`, the relevant CES rules, and `tools/portability.json`. Locate the existing backend interfaces, capability checks, tests, and supported target contracts before designing a change.
2. Preserve the portable C99 backend and CPU-only build/operation. Keep native or experimental code behind the existing boundary; do not add mandatory toolchains or dependencies.
3. Define observable behavior and regression cases first, including diagnostics, failure paths, target selection, and compatibility with existing supported backends.
4. Make a scoped change through existing interfaces. Document why a target API or assembly is needed, the fallback/capability behavior, and supported-target validation.
5. Run focused backend/compiler tests and the repository readiness checks required for the changed components. Verify generated output or target behavior where available.
6. Report files, contracts affected, exact tests and target evidence, portability tier, and remaining unverified platforms.

Do not change the component classification or weaken target checks to fit an implementation. Architectural changes to the protected baseline require the review and approval described in `CES.md`.

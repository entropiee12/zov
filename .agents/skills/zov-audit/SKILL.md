---
name: zov-audit
description: Audit ZOV changes for correctness, portability boundaries, memory safety, dependencies, licensing, and repository engineering policy; use for a focused engineering audit.
---

# ZOV engineering audit

1. Read local `AGENTS.md`, `CES.md` when present, and `CONTRIBUTING.md`; identify the affected component and its policy boundary before judging it.
2. Review the requested scope and diff first. Trace only the call paths, interfaces, tests, and documentation needed to verify the behavior.
3. For compiler components, inspect `tools/portability.json` and apply the assigned CES tier. Do not require POSIX APIs in portable C99 components or reject justified native APIs solely for being native.
4. Check correctness, ownership/lifetime, error paths, bounds and integer operations, compatibility, dependency impact, licensing notices, and relevant regression coverage. Prefer reproducible evidence over speculative concerns.
5. Run targeted checks required by local policy when asked to validate. Distinguish code findings from missing tools, environmental failures, and unverified assumptions.
6. Report findings first, highest severity first, with file/line references, evidence, impact, and a concrete remediation. State “no findings” only after reviewing the relevant diff and contracts; list residual risks and checks not run.

Do not modify the code during an independent audit unless explicitly reassigned. Do not weaken checks or reclassify components to make a finding disappear.

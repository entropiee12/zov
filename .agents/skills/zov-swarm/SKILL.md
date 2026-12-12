---
name: zov-swarm
description: Plan and coordinate parallel ZOV engineering work when a task has independent workstreams; use for agent assignment, integration, and final validation. Do not use for small or tightly coupled tasks.
---

# ZOV swarm workflow

1. Read the repository `AGENTS.md`, `CES.md` when present, and `CONTRIBUTING.md`. Define acceptance criteria and the checks required by those files.
2. Decide whether parallel work will reduce elapsed time. Use no agents for trivial work, one for a small independent audit, and usually two or three for moderate work. Reserve four to six for large, genuinely independent workstreams; never exceed the repository/session limit.
3. Keep a single delegation level by default. Do not ask subagents to create more agents unless a concrete need and supported limit justify it.
4. Give each assignment an objective, relevant paths, exclusive writable files, constraints, required checks, expected deliverables, and completion criteria. Keep shared integration files with one owner.
5. Prefer read-only exploration or review when implementation ownership overlaps. Ask agents for concise findings with file/line references rather than full-file copies or logs.
6. Integrate changes in the primary thread. Inspect the combined diff, resolve conflicts, run required validation, and request an independent review when the change warrants it. Do not treat agent agreement as proof.
7. Report each workstream's status, modified files, checks and results, findings, and blockers. State any checks that could not run.

Do not let delegation bypass repository policy, branch protection, approvals, or review. Do not merge, publish, force-push, or change releases without explicit authorization.

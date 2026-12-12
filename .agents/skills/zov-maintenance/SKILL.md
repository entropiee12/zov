---
name: zov-maintenance
description: Handle bounded ZOV repository maintenance such as stale configuration, duplicated tooling, dependency hygiene, structure, or documentation drift.
---

# ZOV maintenance workflow

1. Read repository policy and inspect the exact maintenance request. Identify the affected owner, consumers, and existing tooling before proposing replacement or removal.
2. Confirm the issue is real with repository evidence such as references, workflow use, build behavior, or document links. Preserve compatibility and license notices.
3. Prefer the smallest change that reduces ongoing maintenance. Reuse existing scripts and pinned tools; avoid new runtime dependencies, broad cleanup, and duplicated frameworks.
4. Update tests, documentation, and configuration references that depend on the changed item. Check that ordinary build/test workflows still work without Codex or optional services.
5. Run focused validation and report changed paths, evidence for the maintenance decision, exact checks/results, and any downstream follow-up.

Do not remove apparently unused public interfaces, files, or dependencies without checking downstream use and repository policy. Keep unrelated cleanup out of the change.

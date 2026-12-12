---
name: zov-pr
description: Prepare a focused ZOV change for pull request review by checking policy, tests, formatting, documentation, and the final diff; use before opening or updating a PR.
---

# Prepare a ZOV pull request

1. Read the repository's `AGENTS.md`, `CES.md` when present, `CONTRIBUTING.md`, and pull request template. Confirm branch and target-branch expectations.
2. Inspect `git status` and the full diff. Keep only requested changes; check generated files, licensing, compatibility, tests, and documentation for consistency.
3. Run the repository's documented readiness script and focused tests. In the compiler repository, follow `CONTRIBUTING.md`: run `make test` and `./pr_ready.py`; run sanitizer or packaging checks when affected. Preserve and report any blocking quality findings.
4. For companion repositories, use their own pinned toolchain and documented checks. If a policy calls for the shared compiler readiness check, use the current compiler checkout and report both revisions.
5. Confirm commands and results from output. Do not claim a check passed when it was skipped, unavailable, or failed; explain the exact limitation.
6. Draft a concise PR title and description covering objective, scope, compatibility, validation, linked issue/approval, and material AI assistance/human verification. State known limitations.

Do not merge the PR, bypass required checks, push with force, modify protected branches, publish releases, or change tags without explicit authorization.

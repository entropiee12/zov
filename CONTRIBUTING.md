# Contributing to zov

Read the [README](README.md) for setup and repository-specific commands. Create a topic branch from `master` and send changes through a pull request. Keep commits focused and include regression coverage for behavior changes.

## Verification

Run `make test`. Follow the CI workflow for sanitizer and packaging checks when those paths change.

Before opening or updating a pull request, run `python3 /path/to/zov/pr_ready.py` from a Zov compiler checkout. Use this repository’s pinned compiler for its own checks. If the pin predates the shared script, run the script on the current compiler checkout and record both revisions.

## Pull request standard

- Use a title that states the change and explain why it is needed. Link the relevant Linear or GitHub issue when one exists.
- Describe changes to user-facing behavior, formats, or supported versions. List any companion PRs and their merge order.
- Record the commands you ran and their outcomes. Include relevant compiler revisions, platforms, and any failures or verification gaps.
- Disclose material AI assistance and specify what you personally reviewed or verified.
- Keep unrelated edits, generated binaries, local paths, and secrets out of the diff. Resolve review feedback and check CI before merging.

GitHub pre-fills this checklist when opening a pull request on the website.

Report vulnerabilities privately using the [security policy](SECURITY.md).

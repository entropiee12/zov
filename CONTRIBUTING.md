# Contributing to zov

Follow [CES.md](CES.md) for compiler policy and review requirements. Read the [README](README.md) for setup and repository-specific commands. Create a topic branch from `master` and send changes through a pull request. Keep commits focused and include regression coverage for behavior changes.

Before changing a compiler, runtime or build component, identify its portability
tier in `tools/portability.json`. Keep platform-specific code behind the documented
boundary, and explain justified native APIs and their target validation in the PR.
Do not change a component's classification just to avoid its requirements. Resolve
applicable unwaived blocking findings, review the CI quality report and rerun
validation after corrections. Distinguish manual review findings and checker
execution failures from passed checks, and report unresolved blockers accurately.

## Verification

Run `make test`. Follow the CI workflow for sanitizer and packaging checks when those paths change.

Before opening or updating a pull request, run `./pr_ready.py` from the repository root.
The local script enforces CES, component classification, applicable POSIX checks,
then builds and tests the compiler and checks its packages. Blocking violations
and checker execution failures stop readiness. Manual review findings remain
visible for the maintainer to assess.
GitHub Actions runs Uncrustify, the pinned zovfmt, Cppcheck, pinned Zovlint,
and ShellCheck. ShellCheck findings are reported as manual review items;
Zovlint style findings are shown in the quality report, while tool failures
fail Code quality. On pull requests from branches in this repository, CI
pushes one quality-fix commit when Uncrustify, zovfmt, or the safe ShellCheck
status fixer changes tracked source files. CI then tests the new commit. CI
posts one updated PR comment with Cppcheck and Zovlint output, ShellCheck
findings, and formatter errors.

For fork pull requests, CI reports formatting differences in the job log and
does not push fixes.
To reproduce the edits, install the formatter pinned in
`tools/pr-ready/zov.toml` and run `zovfmt lib/std`.
For C, use `uncrustify -c uncrustify.cfg --no-backup src/*.c include/*.h`.

## Pull requests

Use the [PR template](.github/pull_request_template.md) to record scope,
compatibility, verification and assistance. Link any dependency review, RFC or
maintainer approval required by [CES](CES.md#review-and-approval).

Report vulnerabilities privately using the [security policy](SECURITY.md).
## GitHub releases

Use this order for each GitHub release description: link to the full version changelog in `entropiee12/zov-docs` first; list the included commits next, each as a shortened linked hash and commit subject only; finish with a `Thanks` list of contributor GitHub usernames only. Do not describe individual contributions or repeat the changelog. Keep the full release breakdown in the documentation changelog.

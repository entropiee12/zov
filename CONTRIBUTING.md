# Contributing to zov

Follow [CES.md](CES.md) for compiler policy and review requirements. Read the [README](README.md) for setup and repository-specific commands. Create a topic branch from `master` and send changes through a pull request. Keep commits focused and include regression coverage for behavior changes.

## Verification

Run `make test`. Follow the CI workflow for sanitizer and packaging checks when those paths change.

Before opening or updating a pull request, run `./pr_ready.py` from the repository root.
The local script builds and tests the compiler and checks its packages.
GitHub Actions runs Uncrustify, the pinned zovfmt, and Cppcheck. On pull
requests from branches in this repository, CI pushes one formatting commit
when Uncrustify or zovfmt changes tracked source files. CI then tests the
new commit. CI posts one updated PR comment with Cppcheck findings and any
formatter errors.

For fork pull requests, CI reports formatting differences in the job log.
To reproduce the edits, install the formatter pinned in
`tools/pr-ready/zov.toml` and run `zovfmt lib/std tools/pkg/main.zov`.
For C, use `uncrustify -c uncrustify.cfg --no-backup src/*.c include/*.h`.

## Pull requests

Use the [PR template](.github/pull_request_template.md) to record scope,
compatibility, verification and assistance. Link any dependency review, RFC or
maintainer approval required by [CES](CES.md#review-and-approval).

Report vulnerabilities privately using the [security policy](SECURITY.md).
## GitHub releases

Format contributor thanks as a simple list of GitHub usernames, for example: `Thanks to @entropiee1, @entropiee2, and @entropiee3.` Do not describe what each contributor did in the thanks list.

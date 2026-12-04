# Contributing to zov

Read the [README](README.md) for setup and repository-specific commands. Create a topic branch from `master` and send changes through a pull request. Keep commits focused and include regression coverage for behavior changes.

## Verification

Run `make test`. Follow the CI workflow for sanitizer and packaging checks when those paths change.

Before opening or updating a pull request, run `./pr_ready.py` from the repository root.
The script requires GitHub access to fetch the formatter pinned in
`tools/pr-ready/zov.toml`, plus [Uncrustify](https://github.com/uncrustify/uncrustify)
and [Cppcheck](https://cppcheck.sourceforge.io/) for the compiler C sources.
It installs the pinned Zov formatter into a temporary directory, formats
`lib/std` and `tools/pkg/main.zov` in place, runs `tools/check-c-quality.sh`
for Uncrustify formatting and Cppcheck analysis, and then rebuilds and tests.
Review and stage any formatting changes before committing.

To format the Zov sources yourself, check out the pinned zovfmt revision,
install it using `zov pkg install /path/to/zovfmt`, and run
`zovfmt lib/std tools/pkg/main.zov` from the compiler repository root.
For the C sources, run `sh tools/check-c-quality.sh`; this applies
`uncrustify.cfg` and runs Cppcheck with `.cppcheck-suppressions`.

## Pull request standard

- Use a title that states the change and explain why it is needed. Link the relevant Linear or GitHub issue when one exists.
- Describe changes to user-facing behavior, formats, or supported versions. List any companion PRs and their merge order.
- Record the commands you ran and their outcomes. Include relevant compiler revisions, platforms, and any failures or verification gaps.
- Disclose material AI assistance and specify what you personally reviewed or verified.
- Keep unrelated edits, generated binaries, local paths, and secrets out of the diff. Resolve review feedback and check CI before merging.

GitHub pre-fills this checklist when opening a pull request on the website.

Report vulnerabilities privately using the [security policy](SECURITY.md).

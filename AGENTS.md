# zov agent guide

## Shared Zov standards

- Keep scope focused. Check the owning repository and its current contract before changing a shared interface. Update affected consumers, fixtures, and docs together when behavior changes.
- Write first-party Zov tool logic in Zov. Preserve the compiler's C99 build path. Use existing host-language adapters where the platform requires them and keep the boundary narrow.
- Preserve documented behavior, exit codes, and public formats by default. Record compatibility changes and test the failing case when fixing a regression.
- Use the repository's documented validation commands. Report the exact checks run and any failures or platform gaps. Keep generated binaries, build output, caches, credentials, and machine-specific paths out of commits.
- Credit AI assistance accurately in the PR when it contributed. The maintainer owns language design and project direction.

- Before opening or updating a PR in any Zov repository, run the compiler’s shared `pr_ready.py` from a Zov compiler checkout. Run `python3 /path/to/zov/pr_ready.py` from any directory, or `python3 pr_ready.py` at the compiler root. Use the repository’s pinned compiler revision for its own checks. If that revision predates `pr_ready.py`, run the shared check on the current compiler checkout and record both revisions. Run the repository’s own checks as well.

## Repository guidance

- Treat the compiler and its tests as the source of truth for accepted syntax and semantics. Keep language design changes explicit. Preserve the C99 backend, ownership checks, diagnostics, and documented CLI behavior.
- Check the affected compiler, runtime, standard library, package tooling, and downstream consumers before changing a shared interface. Keep compiler regression fixtures with the behavior they exercise.
- Use `make test` for a focused test run. Consult the CI workflow for sanitizer and packaging coverage.
- Target `master` through a pull request and follow branch protections.

# zov agent guide

## Shared Zov standards

- Keep scope focused. Check the owning repository and its current contract before changing a shared interface. Update affected consumers, fixtures, and docs together when behavior changes.
- Write first-party Zov tool logic in Zov. Preserve the compiler's C99 build path. Use existing host-language adapters where the platform requires them and keep the boundary narrow.
- Preserve documented behavior, exit codes, and public formats by default. Record compatibility changes and test the failing case when fixing a regression.
- Use the repository's documented validation commands. Report the exact checks run and any failures or platform gaps. Keep generated binaries, build output, caches, credentials, and machine-specific paths out of commits.
- Credit AI assistance accurately in the PR when it contributed. The maintainer owns language design and project direction.

- Before opening or updating a PR in any Zov repository, run the compiler’s shared `pr_ready.py` from a Zov compiler checkout. Run `./pr_ready.py` from the compiler root. Use the repository’s pinned compiler revision for its own checks. If that revision predates `pr_ready.py`, run the shared check on the current compiler checkout and record both revisions. Run the repository’s own checks as well.

## Repository guidance

- Treat the compiler and its tests as the source of truth for accepted syntax and semantics. Keep language design changes explicit. Preserve the C99 backend, ownership checks, diagnostics, and documented CLI behavior.
- Check the affected compiler, runtime, standard library, package tooling, and downstream consumers before changing a shared interface. Keep compiler regression fixtures with the behavior they exercise.
- Use `make test` for a focused test run. Consult the CI workflow for sanitizer and packaging coverage.
- Target `master` through a pull request and follow branch protections.

## Official GitHub releases (maintainer @entropiee12 only)

Apply this section only when the maintainer, `@entropiee12`, requests an official GitHub release. A version bump, a request from another person, or an ordinary pull request is not release authorization.

Before tagging or publishing a release:

1. Update the release documentation in `entropiee12/zov-docs` and keep it on the documented site:
   - `src/content/docs/language/specification.md`: align the release specification with the compiler and tests at the release commit. State changed syntax, semantics, backend requirements, and compatibility explicitly; mark behavior that is still unspecified instead of guessing.
   - `src/content/docs/releases/changelog.md`: add the version and release date, group notable changes, record compatibility impacts, and link the specification.
2. Include a commit inventory covering the previous version tag through the release commit. Use full commit hashes with GitHub links and concise summaries; merge-only commits may be omitted when the individual commits are listed. Keep the changelog and GitHub release notes consistent with this inventory.
3. Thank every contributor in the changelog and GitHub release notes by GitHub username, using linked `@username` mentions. Derive the list from the included commits and pull requests across the Zov repositories represented in the release, not from display names or email addresses. Do not invent contributors or credit people for unrelated work.
4. Run `python3 pr_ready.py` in the compiler checkout and `npm run build` in the documentation checkout. Confirm the version references agree, the commits are pushed, and the release tag will identify the reviewed commit on `master`.
5. Publish the versioned tag and GitHub release with the specification and changelog links, the commit inventory, contributor thanks, supported-platform notes, release archives, and `SHA256SUMS`. Do not replace the documentation links with release-note-only copies of the spec or changelog.

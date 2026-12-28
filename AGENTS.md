# zov agent guide

## Compiler standards

Follow [CES.md](CES.md) for compiler and build policy and
[CONTRIBUTING.md](CONTRIBUTING.md) for repository checks and PR procedure.
For downstream repositories, use their pinned compiler revision for their own
checks. If that revision predates the shared readiness script, use the current
compiler checkout for the shared check and report both revisions.

## Repository guidance

- Treat the compiler and its tests as the source of truth for accepted syntax and semantics. Keep language design changes explicit. Preserve the C99 backend, ownership checks, diagnostics, and documented CLI behavior.
- Before changing compiler or host code, identify its tier in `tools/portability.json` and the applicable CES rules. Preserve its current boundary. Resolve unwaived blocking findings; do not reclassify code to avoid a check or force POSIX APIs into portable or native components where they do not belong.
- Check the affected compiler, runtime, standard library, package tooling, and downstream consumers before changing a shared interface. Keep compiler regression fixtures with the behavior they exercise.
- Use `make test` for a focused test run. Consult the CI workflow for sanitizer and packaging coverage.
- Review the CI quality report, correct applicable blocking findings, and rerun validation after corrections. Document justified native APIs and target validation. Report manual review findings, execution failures and unresolved blockers accurately; do not mark work complete while applicable blocking violations remain.
- Target `master` through a pull request and follow branch protections.

## Official GitHub releases (maintainer @entropiee12 only)

Apply this section only when the maintainer, `@entropiee12`, requests an official GitHub release. A version bump, a request from another person, or an ordinary pull request is not release authorization.

Before tagging or publishing a release:

1. Update the release documentation in `entropiee12/zov-docs` and keep it on the documented site:
   - `src/content/docs/language/specification.md`: align the release specification with the compiler and tests at the release commit. State changed syntax, semantics, backend requirements, and compatibility explicitly; mark behavior that is still unspecified instead of guessing.
   - `src/content/docs/releases/changelog.md`: add the version and release date, group notable changes, record compatibility impacts, and link the specification.
2. Keep the full commit inventory in the changelog, covering the previous version tag through the release commit with full GitHub-linked hashes and concise summaries. In the GitHub release description, list included commits with shortened linked hashes and commit subjects only, after the full changelog link.
3. Thank every contributor in the changelog and GitHub release notes by GitHub username, using linked `@username` mentions. Put a username-only `Thanks` list after the release commit list; do not describe individual contributions. Derive the list from the included commits and pull requests across the Zov repositories represented in the release, not from display names or email addresses. Do not invent contributors or credit people for unrelated work.
4. Run `python3 pr_ready.py` in the compiler checkout and `npm run build` in the documentation checkout. Confirm the version references agree, the commits are pushed, and the release tag will identify the reviewed commit on `master`.
5. Publish the versioned tag and GitHub release with the full version changelog link first, followed by shortened linked commit hashes with commit subjects only, then a username-only `Thanks` list. Keep the full release breakdown in `zov-docs`; attach release archives and `SHA256SUMS` as assets.

## AI co-author trailers

When Claude Code, Codex, or ChatGPT Work materially contributes to a new commit, include that platform’s official `Co-authored-by` trailer exactly once. For Codex, including work through ChatGPT Work, use `Co-authored-by: Codex <noreply@openai.com>`. For Claude Code, use its built-in trailer. Use another platform’s trailer only when its official identity is verified; otherwise omit it. Never invent a trailer or backfill an earlier commit. This does not replace the required pull request disclosure of material AI assistance and human verification.

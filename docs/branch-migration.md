# Integration branch migration

## Current branch roles and settings

The official repository set audited for ENT-111 is `zov`, `zovutils`,
`zovlint`, `zovfmt`, `zov-lsp`, `zov-extensions` and `zov-docs`.
Their current default integration branches remain unchanged:

| Repository | Current default | Integration migration preflight | Protection status observed |
| --- | --- | --- | --- |
| zov | `master` | [#60 merged](https://github.com/entropiee12/zov/pull/60) | Active ruleset 28278560, named Protect master |
| zovutils | `master` | [#6 open, draft](https://github.com/entropiee12/zovutils/pull/6) | Active ruleset 28361328, named Protect default branch |
| zovlint | `main` | [#8 merged](https://github.com/entropiee12/zovlint/pull/8) | No active repository ruleset found; add and verify protection before cutover |
| zovfmt | `main` | [#10 merged](https://github.com/entropiee12/zovfmt/pull/10) | Active ruleset 28360925 |
| zov-lsp | `main` | [#10 merged](https://github.com/entropiee12/zov-lsp/pull/10) | Active ruleset 28361146 |
| zov-extensions | `main` | [#9 merged](https://github.com/entropiee12/zov-extensions/pull/9) | Active ruleset 28361295 |
| zov-docs | `main` | [#12 merged](https://github.com/entropiee12/zov-docs/pull/12) | Active ruleset 28361106 |

The ruleset observations are a point-in-time read. Export and review each full
ruleset and required-check name again immediately before settings changes. No
`stable` default branch has been created or selected. No existing branch was
reclassified as `experimental`; the Experimental project's readiness gates
remain separate.

## Preflight result and blockers

The compiler preflight updates installer, workflow, documentation and compiler
references for the eventual integration branch. Compatibility PRs were merged
for zovlint, zovfmt, zov-lsp, zov-extensions and zov-docs. The zovutils PR only
removes the hard-coded default-branch qualifier from its parity badge. It is
still draft because its current CI run fails independently of that README diff:
macOS x86-64/ARM64 cannot resolve `stdlib::mkdtemp` through the selected C
header, and Linux ARM64 has an `od -t fL` byte-parity spacing mismatch. Copilot
recommended approval for the README-only change, but the failing checks have not
been treated as passes. Resolve these source/test failures and rerun the full
workflow before merging that preflight.

The `zovlint` protection gap also blocks a safe all-repository cutover. Create
a ruleset for its actual integration branch with required PR checks, no force
push and no branch deletion, then verify the equivalent protection on the new
`stable` branch. Do not change repository defaults until the zovutils preflight
is green and all seven repositories have reviewed rulesets, required-check
names, open-PR inventories, workflow filters, release/install references and
rollback refs.

## Cutover checklist

- [X] Audit the seven official repositories and classify the current integration branches by their actual use; no research branch is misidentified as an integration branch.
- [X] Merge compatible staged references in six repositories; retain the zovutils blocker above as open work.
- [ ] Fix zovutils macOS C import and Linux ARM64 parity failures; pass its workflow and merge its preflight PR.
- [ ] Add reviewed branch protection to zovlint and export all seven rulesets, including required checks.
- [ ] Recheck open PR bases/heads, nightly and release triggers, raw installer URLs, badges, docs deployment, cross-repo pins, scripts and local checkout instructions.
- [ ] Record current default SHAs, tags and a rollback plan; confirm protections on `stable` before settings cutover.
- [ ] Obtain maintainer approval for coordinated rename/default-branch settings; preserve history, tags and topic branches. Do not rename a research branch or merge experimental wholesale.
- [ ] After cutover, verify CI, installations, nightly/release publishing, Pages deployment, clean clones and local remotes. Stop subsequent renames and restore recorded refs if any repository fails.

## Local checkout after an approved cutover

For each repository, replace OLD with its previous integration branch:

```sh
git branch -m OLD stable
git fetch origin
git branch --set-upstream-to=origin/stable stable
git remote set-head origin -a
```

The rename may retarget PR bases and does not redirect old raw-content URLs.
Keep any compatibility reference explicit, protected and maintained. Preserve
the TinyCC submodule's gitlink pin and all automation-state branches such as
nightly publication state. Never disable protection to bypass a failed check.

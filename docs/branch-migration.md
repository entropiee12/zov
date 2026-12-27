# Integration branch migration

## Current branch roles and settings

The official repository set audited for ENT-111 is `zov`, `zovutils`,
`zovlint`, `zovfmt`, `zov-lsp`, `zov-extensions` and `zov-docs`.
Their current default integration branches remain unchanged:

| Repository | Current default | Integration migration preflight | Protection status observed |
| --- | --- | --- | --- |
| zov | `master` | [#60 merged](https://github.com/entropiee12/zov/pull/60) | Active ruleset 28278560, named Protect master |
| zovutils | `master` | [#6 merged](https://github.com/entropiee12/zovutils/pull/6) | Active rulesets 28361328 (Protect default branch) and 28895495 (Require pull requests to default branch) |
| zovlint | `main` | [#8 merged](https://github.com/entropiee12/zovlint/pull/8) | Active ruleset 28895487, named Require pull requests to default branch |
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
for all seven repositories, including zovutils
[#6](https://github.com/entropiee12/zovutils/pull/6). Its README-only PR merged
after the required CI gate passed; platform matrix jobs were skipped for that
change. The zovutils default-branch workflow has since passed on the latest
checked run (2026-12-25, [GNU Coreutils parity](https://github.com/entropiee12/zovutils/actions/runs/51847051848)). The earlier macOS `stdlib::mkdtemp` and Linux ARM64
`od -t fL` failures are no longer current blockers.

An active zovlint ruleset now exists. Review its required checks and export all
seven rulesets again immediately before a cutover. Do not change repository
defaults until the required checks, open-PR inventories, workflow filters,
release/install references and rollback refs have been reviewed for all seven
repositories.

## Cutover checklist

- [X] Audit the seven official repositories and classify the current integration branches by their actual use; no research branch is misidentified as an integration branch.
- [X] Merge compatible staged references in all seven repositories.
- [X] Merge the zovutils preflight PR and confirm its workflow passes.
- [ ] Review zovlint's active ruleset and export all seven rulesets, including required checks.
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

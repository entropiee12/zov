# Integration branch migration

## Branch roles and live settings

Audit taken for ENT-111. An integration branch accepts maintained changes,
feeds a release or deployment, or is the base for normal PRs. Backup, topic
and automation-state branches keep their current purpose. No active research
branch was identified in these repositories. Creating `experimental` depends
on the Zov Experimental project's readiness gates.

| Repository | Integration branch | Protection and active migration dependencies |
| --- | --- | --- |
| zov | master | Default-branch ruleset 28278560 requires PRs, review-thread resolution, Linux x86-64 and macOS checks, and prevents deletion and force pushes. Update CI and the badge, both raw installers, contributor and release instructions, and external consumers. Track open PR #57 and newer drafts. |
| zov-docs | main | Ruleset 28361106. Deploy workflow filters and compares main. Audit installation and build instructions and GitHub Pages deployment settings. |
| zov-extensions | main | Ruleset 28361295. Its nightly workflow reads the zov-lsp integration SHA. Preserve the nightly-state branch used to store the last published revision. Open PR #6 targeted main at audit time. |
| zov-lsp | main | Ruleset 28361146. Raw shell installer and extension nightly consumer refer to main. Keep nightly-state for automation. Open PR #4 targeted main at audit time. |
| zovfmt | main | Ruleset 28360925. Formatter CI has a main trigger. The compiler pins a commit, which must keep resolving. Open PR #9 targeted main at audit time. |
| zovlint | main | No active default-branch ruleset returned. Review and approve protection and required CI before changing its integration branch. Linter CI has a main trigger. |
| zovutils | master | Ruleset 28361328. Parity badge and contributor instructions refer to master. Open PRs #2, #3 and #4 targeted master at audit time. |

The compiler's TinyCC submodule uses a Git commit pin on the upstream
repository. Preserve it. Confirm the official repository roster with the maintainer
before scheduling settings changes. The account's `zovdoc` branch endpoint
returned 404 during the audit.

## Preflight and staged cutover

- [ ] Land reviewed compatibility PRs that allow old and new integration refs.
  Keep publication tied to the actual default branch so both refs can't publish
  the same nightly. Test docs deployment and downstream nightly ref resolution
  against both names where applicable.
- [ ] Refresh open PR base and head inventories, required-check names and run
  outcomes immediately before rename. Record the default SHA, ruleset JSON,
  release tags and any branch-qualified dependency references. Require a
  default-branch ruleset on each integration branch during the transition.
- [ ] Select a raw installer compatibility policy. GitHub does not redirect old
  raw URLs on branch rename. An approved old-name compatibility ref can serve
  last-known installers, with its update policy and protection documented.
  Verify both shell and PowerShell URLs end to end and update the README and
  documentation in staged PRs.
- [ ] Obtain maintainer approval for settings cutover. Rename each actual
  integration branch to `stable` with GitHub’s branch-rename operation.
  Coordinate zov-lsp with zov-extensions. Preserve tags and history.
- [ ] Verify required checks still bind, push and PR events run, open PR bases
  retarget, remotes resolve, published install URLs work, and nightly/release
  triggers and Pages deployment still have the intended scope. Inspect open PR
  heads before rename because GitHub closes PRs whose head branch is renamed.
- [ ] Update badges, remaining contributor instructions and branch-qualified
  references. Publish the local checkout steps and check that a clean clone
  tracks `origin/stable`.

See [GitHub branch rename behavior](https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/managing-branches-in-your-repository/renaming-a-branch)
for PR retargeting and raw URL behavior.

## Local checkouts

After the approved cutover, replace OLD with the repository's previous
integration branch.

```sh
git branch -m OLD stable
git fetch origin
git branch --set-upstream-to=origin/stable stable
git remote set-head origin -a
```

If the cutover fails required checks or breaks publishing, stop subsequent
renames. Restore the old default reference and its protection at the recorded
commit or reverse the rename as approved. Recheck PR bases, scheduled workflows
and raw install URLs. Leave topic branches, automation branches and tags intact.

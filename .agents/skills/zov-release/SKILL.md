---
name: zov-release
description: Validate ZOV release readiness, version consistency, packaging, platform evidence, and release notes; use for preparation only unless the maintainer explicitly authorizes publication.
---

# ZOV release readiness

1. Read `AGENTS.md`, release documentation, `CONTRIBUTING.md`, and the applicable platform/package instructions. Confirm the requested version and release scope.
2. Compare the source version, documented specification, changelog, package metadata, installers, and existing tags. Do not invent behavior for unspecified language features.
3. Inventory commits and contributors from the release range. Keep the full breakdown in the changelog and follow its required structure and links.
4. Validate archives, checksums, package contents, supported targets, and release-specific checks. Record exact commands, commits, targets, outcomes, and gaps.
5. Prepare release notes and a readiness summary. Separate verified results from assumptions and target coverage that remains untested.

Release preparation does not authorize publication. Do not create or move tags, publish assets/releases, or change protected branches unless the maintainer explicitly authorizes those actions. In the compiler repository, follow the release gate and required cross-repository documentation checks in `AGENTS.md`.

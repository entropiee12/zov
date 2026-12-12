---
name: zov-review
description: Independently review a ZOV changeset for defects, contract breaks, portability issues, missing tests, and maintainability risks; use when asked for a review.
---

# Independent ZOV review

1. Read applicable `AGENTS.md`, `CES.md`, and `CONTRIBUTING.md`, then inspect the base/head diff and changed paths independently of the implementation summary.
2. Trace changed behavior into callers, interfaces, tests, build rules, and documentation. For compiler code, verify its portability classification and applicable CES requirements.
3. Prioritize actionable defects and regressions: incorrect behavior, compatibility breaks, unsafe error paths, missing boundary checks, platform leakage, weakened tests, or broken contributor/release workflows.
4. Validate suspicious findings against concrete code or a focused check where feasible. Do not report style preferences as defects or speculate without evidence.
5. Return findings first with severity and precise file/line references, evidence, impact, and suggested fix. If none are found, say so and list scope, checks, and unverified risks.

Do not modify the changeset or approve it merely because checks pass. Do not merge or bypass required review.

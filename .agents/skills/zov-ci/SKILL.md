---
name: zov-ci
description: Diagnose a failing ZOV CI job, classify the failure, reproduce it with existing tools, and make a scoped fix without weakening required checks.
---

# Investigate ZOV CI

1. Identify the repository, exact commit, workflow, job, platform, and failing step. Read that workflow and local engineering guidance before changing it.
2. Classify the failure as a source regression, workflow/path-filter error, flaky test, dependency/toolchain issue, or external service/environment failure. Use logs and changed paths as evidence.
3. Reproduce the narrow failing command locally when possible, using pinned tools and repository instructions. Avoid unrelated full builds when a targeted check can establish the cause.
4. Make the smallest fix within the assigned files. Preserve required jobs, branch protections, platform coverage, and quality gates. Never silence a failure by loosening assertions, skipping required paths, or suppressing the underlying diagnostic.
5. Run the failing command and relevant neighboring checks again. Report the commit, cause, changed files, exact commands/results, and any remaining infrastructure limitation.

Do not rerun or alter external workflows unless requested or necessary to verify a submitted change. Never expose secrets from logs.

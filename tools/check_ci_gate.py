#!/usr/bin/env python3
"""Validate path-gated CI results before stable required checks can pass."""

from __future__ import annotations

import argparse


MATRIX_JOBS = (
    "quality-matrix",
    "test-linux-matrix",
    "test-macos-matrix",
    "test-posix-make",
    "test-linux-arm64",
    "test-macos-x86_64",
    "test-windows",
    "test-freebsd",
)


def validate_results(event: str, docs_only: bool, classifier: str,
                     docs_validation: str, results: dict[str, str]) -> list[str]:
    errors: list[str] = []
    if classifier != "success":
        errors.append(f"changed-path classifier concluded {classifier}")
    if docs_only:
        if docs_validation != "success":
            errors.append(f"documentation validators concluded {docs_validation}")
    elif docs_validation != "skipped":
        errors.append(f"unexpected documentation-validator conclusion: {docs_validation}")

    for job in MATRIX_JOBS:
        conclusion = results.get(job, "missing")
        intentionally_skipped = job == "test-freebsd" and event == "pull_request"
        if docs_only:
            if job == "test-freebsd" and intentionally_skipped:
                if conclusion != "skipped":
                    errors.append(f"{job} should remain skipped on pull requests, got {conclusion}")
            elif conclusion != "skipped":
                errors.append(f"docs-only change should skip {job}, got {conclusion}")
        elif intentionally_skipped:
            if conclusion != "skipped":
                errors.append(f"{job} should remain skipped on pull requests, got {conclusion}")
        elif conclusion != "success":
            errors.append(f"full CI job {job} concluded {conclusion}")
    return errors


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--event", required=True)
    parser.add_argument("--docs-only", choices=("true", "false"), required=True)
    parser.add_argument("--classifier", required=True)
    parser.add_argument("--docs-validation", required=True)
    for job in MATRIX_JOBS:
        parser.add_argument(f"--{job}", required=True)
    args = parser.parse_args()
    results = {job: getattr(args, job.replace("-", "_")) for job in MATRIX_JOBS}
    errors = validate_results(
        args.event,
        args.docs_only == "true",
        args.classifier,
        args.docs_validation,
        results,
    )
    if errors:
        print("CI gate failed:")
        for error in errors:
            print(f"- {error}")
        return 1
    print("CI gate passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

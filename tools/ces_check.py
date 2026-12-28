#!/usr/bin/env python3
"""Report changes that require compiler engineering review."""

import re
from pathlib import PurePosixPath

from ces_common import Finding, changed_paths, matches, run, text_at

POLICY_FILES = {
    "CES.md", "tools/ces-rules.json", "tools/portability.json",
    "tools/ces_common.py", "tools/ces_check.py", "tools/posix_check.py",
    "tools/portability_check.py", "tools/test_ces_checks.py",
    "tools/test_portability_checks.py", "docs/portability.md", "AGENTS.md",
    "CONTRIBUTING.md", ".github/pull_request_template.md", "pr_ready.py",
    ".github/workflows/ci.yml",
}


def is_rust_benchmark_fixture(path):
    """Benchmark-only Rust fixtures are not compiler implementation sources."""
    parts = PurePosixPath(path).parts
    return len(parts) >= 4 and parts[:3] == ("bench", "workloads", "rust")


def check(args, config):
    metadata = args.metadata or ""
    review_record = re.search(
        r"(?mi)^CES-Review:\s+(dependency|rfc|amendment)\s+(\S.*)$", metadata
    )

    changed = changed_paths(args.root, args.base)
    if changed & POLICY_FILES and not (
        review_record and review_record.group(1) == "amendment"
    ):
        changed_policy = ", ".join(sorted(changed & POLICY_FILES))
        yield Finding("CES.md", 1, "CES-016", "error",
                      f"Policy or enforcement files changed without an amendment review record: {changed_policy}.",
                      "Add CES-Review: amendment <maintainer-reviewed decision link> to the PR description.")
    for path in sorted(changed):
        if matches(path, config["dependencies"]):
            yield Finding(path, 1, "CES-007", "review", "Dependency or pin changed.",
                          "Update the inventory and link the dependency decision.")
        if matches(path, config["vendor"]):
            continue
        source = text_at(args.root, path)
        name = PurePosixPath(path)
        if (source and (name.suffix == ".rs" or name.name in {"Cargo.toml", "Cargo.lock"})
                and not (name.suffix == ".rs" and is_rust_benchmark_fixture(path))):
            yield Finding(path, 1, "CES-002", "error", "Rust or Cargo source added or changed.",
                          "Use an allowed language or obtain a foundational amendment.")
        if source and matches(path, config["implementation"]):
            allowed = {".c", ".h", ".zov", ".md", ".toml"}
            if name.suffix.lower() not in allowed:
                yield Finding(path, 1, "CES-002", "review", "Non-baseline implementation file.",
                              "Document its language, scope and required approval.")
        if matches(path, config["protected"]):
            yield Finding(path, 1, "CES-001", "review", "Protected baseline file changed.",
                          "Record compatibility and link an amendment if the baseline changes.")
        if matches(path, ["experimental/*", "experiments/*"]):
            yield Finding(path, 1, "CES-010", "review", "Experiment changed.",
                          "Confirm experimental isolation and link the approved RFC.")
        for license_scope in config["licenses"]:
            expected = license_scope["spdx"]
            if (source and name.suffix in {".c", ".h", ".zov"}
                    and matches(path, license_scope["include"])
                    and not matches(path, license_scope.get("exclude", []))):
                first_lines = "\n".join(source.splitlines()[:16])
                if not re.search(rf"SPDX-License-Identifier:\s*{re.escape(expected)}(?:\s|\*/|$)", first_lines):
                    yield Finding(path, 1, "CES-006", "review", f"Expected {expected} SPDX notice.",
                                  "Check the component license and existing notices before changing them.")

    if review_record:
        yield Finding("CES.md", 1, "CES-008", "note", "Review metadata supplied.",
                      "The maintainer verifies the decision against the actual change.")
    elif any(matches(path, config["dependencies"] + config["protected"] + ["experimental/*", "experiments/*"])
             for path in changed):
        yield Finding("CES.md", 1, "CES-008", "review", "No CES review record supplied.",
                      "When required, add a CES-Review line with the review type and its link.")


if __name__ == "__main__":
    raise SystemExit(run(__doc__, check, change_based=True))

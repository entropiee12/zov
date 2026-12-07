"""Common repository inputs and output for CES migration diagnostics."""

import argparse
from dataclasses import asdict, dataclass
from fnmatch import fnmatchcase
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


@dataclass(frozen=True, order=True)
class Finding:
    path: str
    line: int
    rule: str
    severity: str
    message: str
    remediation: str


def matches(path, patterns):
    return any(fnmatchcase(path, pattern) for pattern in patterns)


def git(root, *args):
    return subprocess.check_output(["git", *args], cwd=root)


def paths(root, *args):
    return {os.fsdecode(item) for item in git(root, *args, "-z").split(b"\0") if item}


def changed_paths(root, base):
    comparison = os.fsdecode(git(root, "merge-base", base, "HEAD")).strip() if base else "HEAD"
    changed = paths(root, "diff", "--name-only", "--no-renames", comparison)
    changed |= paths(root, "diff", "--name-only", "--no-renames", "HEAD")
    changed |= paths(root, "diff", "--cached", "--name-only", "--no-renames")
    return changed | paths(root, "ls-files", "--others", "--exclude-standard")


def text_at(root, path):
    candidate = root / path
    if candidate.is_symlink() or not candidate.is_file():
        return ""
    return candidate.read_text(encoding="utf-8", errors="replace")


def run(description, check, *, change_based=False):
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument("--json", action="store_true", help="emit a JSON array")
    parser.add_argument("--root", type=Path, default=ROOT, help="Git checkout to inspect")
    if change_based:
        parser.add_argument("--base", help="compare to the merge base of this ref and HEAD")
        parser.add_argument("--metadata", help="review metadata, for example from the PR body")
    args = parser.parse_args()

    try:
        config = json.loads((ROOT / "tools/ces-rules.json").read_text(encoding="utf-8"))
        if config["version"] != 2:
            raise ValueError("unsupported CES rule configuration version")
        waivers = {}
        for entry in config["exceptions"]:
            for key in ("path", "rule", "rationale", "approval", "review_condition"):
                if not isinstance(entry[key], str) or not entry[key].strip():
                    raise ValueError(f"invalid exception field {key}")
            if isinstance(entry["line"], bool) or not isinstance(entry["line"], int) or entry["line"] < 1:
                raise ValueError("exception line must be a positive integer")
            if any(char in entry["path"] for char in "*?["):
                raise ValueError("exception paths must be exact")
            key = (entry["path"], entry["rule"], entry["line"])
            if key in waivers:
                raise ValueError(
                    f"duplicate waiver for {entry['path']} {entry['rule']} line {entry['line']}"
                )
            waivers[key] = entry
        findings = sorted(set(check(args, config)))
        waived = [(finding, waivers[(finding.path, finding.rule, finding.line)]) for finding in findings
                  if (finding.path, finding.rule, finding.line) in waivers]
        findings = [finding for finding in findings
                    if (finding.path, finding.rule, finding.line) not in waivers]
    except (OSError, ValueError, KeyError, TypeError, subprocess.CalledProcessError) as error:
        print(f"CES checker error: {error}", file=sys.stderr)
        return 2

    if args.json:
        print(json.dumps([asdict(finding) for finding in findings], indent=2))
    else:
        counts = {severity: sum(item.severity == severity for item in findings)
                  for severity in ("error", "review", "note")}
        print("Passed checks: checker executed successfully.")
        print(f"Blocking violations: {counts['error']}")
        print(f"Manual review findings: {counts['review']}")
        print(f"Approved waivers: {len(waived)}")
        print("Non-applicable requirements: see the declared checker scope.")
        for item in findings:
            print(f"{item.path}:{item.line}: {item.severity} {item.rule}: "
                  f"{item.message} {item.remediation}")
        for item, waiver in waived:
            print(f"{item.path}:{item.line}: approved waiver {item.rule}: {waiver['rationale']} "
                  f"(approval: {waiver['approval']}; review: {waiver['review_condition']})")
    return int(any(item.severity == "error" for item in findings))

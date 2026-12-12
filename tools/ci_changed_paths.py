#!/usr/bin/env python3
"""Fail-closed changed-path classification for the GitHub Actions CI matrix."""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path


DOC_FILES = {
    "README.md",
    "CONTRIBUTING.md",
    "SECURITY.md",
    "BRAND.md",
    "CES.md",
    "LICENSING.md",
    "runtime/README.md",
    "LICENSES/README.md",
}


@dataclass(frozen=True)
class Classification:
    docs_only: bool
    paths: tuple[str, ...] = ()
    reason: str = ""


def is_allowlisted_doc(path: str) -> bool:
    """Return whether a path is explicitly part of the docs-only allowlist."""
    if path in DOC_FILES:
        return True
    return path.startswith("docs/") and path.endswith(".md")


def is_allowlisted_codex_support(path: str) -> bool:
    """Return whether a path belongs to optional Codex contributor support."""
    return (
        path == ".gitignore"
        or path.startswith(".codex/") and path.endswith(".toml")
        or path.startswith(".agents/skills/") and path.endswith("/SKILL.md")
        or path.startswith("docs/codex/") and path.endswith(".md")
    )


def parse_name_status_z(data: bytes) -> tuple[str, ...]:
    """Parse `git diff --name-status -z`, including R/C two-path records."""
    if not data:
        raise ValueError("empty diff data")
    fields = data.split(b"\0")
    if fields[-1] != b"":
        raise ValueError("diff data is not NUL terminated")
    fields.pop()
    paths: list[str] = []
    index = 0
    while index < len(fields):
        status = fields[index].decode("ascii")
        index += 1
        if status in {"A", "D", "M", "T", "U", "X", "B"}:
            count = 1
        elif status.startswith("R") or status.startswith("C"):
            if not status[1:].isdigit():
                raise ValueError(f"unknown rename/copy status: {status!r}")
            count = 2
        else:
            raise ValueError(f"unknown diff status: {status!r}")
        if index + count > len(fields):
            raise ValueError(f"incomplete {status!r} diff record")
        for raw_path in fields[index : index + count]:
            if not raw_path:
                raise ValueError("empty path in diff data")
            path = raw_path.decode("utf-8")
            # Paths are repository relative. Refuse unusual paths rather than
            # letting a malformed record qualify for the lightweight lane.
            if path.startswith("/") or "\\" in path or ".." in Path(path).parts:
                raise ValueError(f"unsafe or unrecognized path: {path!r}")
            paths.append(path)
        index += count
    if not paths:
        raise ValueError("diff contains no paths")
    return tuple(paths)


def classify_paths(paths: tuple[str, ...]) -> Classification:
    if not paths:
        return Classification(False, reason="no changed paths")
    if all(is_allowlisted_doc(path) for path in paths):
        return Classification(True, paths, "all changed paths are allowlisted documentation")
    if all(is_allowlisted_doc(path) or is_allowlisted_codex_support(path) for path in paths):
        return Classification(True, paths, "all changed paths are docs or Codex support")
    return Classification(False, paths, "change outside docs and Codex support allowlists")


EXECUTABLE_INLINE = re.compile(
    r"(?i)(?:^|\s)(?:\.\.?/|(?:sudo\s+)?(?:make|cmake|cc|gcc|clang|zovc?|"
    r"python(?:3)?|bash|sh|git|curl|wget|npm|cargo|go|tar|install|echo|printf|"
    r"cd|export|pkg|docker|node|pip(?:3)?|apt(?:-get)?|brew|uncrustify|cppcheck))"
    r"(?:\s|$)"
)


def contains_executable_example(content: str) -> bool:
    """Conservatively detect code blocks and command-like Markdown examples."""
    if re.search(r"(?m)^[ \t]*(?:`{3,}|~{3,})", content):
        return True
    if re.search(r"(?m)^(?: {4,}|\t)\S", content):
        return True
    if re.search(r"(?is)<(?:pre|code|script)\b", content):
        return True
    if re.search(r"(?m)^\s*(?:\$|%|PS>)\s*\S", content):
        return True
    if re.search(
        r"(?im)^\s*(?:#include\b|fn\s+\w+\s*\(|def\s+\w+\s*\(|"
        r"function\s+\w+\s*\(|(?:const|let|var)\s+\w+\s*=|"
        r"(?:int|void|char|bool|float|double)\s+\w+\s*\()",
        content,
    ):
        return True
    for match in re.finditer(r"(?<!`)`([^`\n]+)`(?!`)", content):
        span = match.group(1).strip()
        if EXECUTABLE_INLINE.search(span) or re.search(
            r"(?:[{}();=]|=>|->|::|&&|\|\||\s-[A-Za-z])", span
        ):
            return True
    return False


def read_revision_doc(repo: Path, revision: str, path: str) -> str | None:
    """Read one committed documentation file; return None when absent."""
    tree = subprocess.run(
        ["git", "--literal-pathspecs", "ls-tree", "-rz", "--full-tree", revision, "--", path],
        cwd=repo,
        check=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    records = [record for record in tree.stdout.split(b"\0") if record]
    if not records:
        return None
    for record in records:
        metadata, record_path = record.split(b"\t", 1)
        mode, object_type, object_id = metadata.split(b" ", 2)
        if record_path.decode("utf-8") != path:
            continue
        if mode == b"120000" or object_type != b"blob":
            raise ValueError(f"documentation path is a symlink or non-file: {path}")
        blob = subprocess.run(
            ["git", "cat-file", "blob", object_id.decode("ascii")],
            cwd=repo,
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        return blob.stdout.decode("utf-8")
    return None


def added_lines(repo: Path, base: str, head: str, path: str) -> str:
    """Return added lines for a path so unchanged examples do not block CI."""
    result = subprocess.run(
        ["git", "diff", "--no-ext-diff", "--no-textconv", "--unified=0", base, head, "--", path],
        cwd=repo,
        check=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    lines = []
    for line in result.stdout.decode("utf-8").splitlines():
        if line.startswith("+") and not line.startswith("+++"):
            lines.append(line[1:])
    return "\n".join(lines)


def documentation_is_safe(repo: Path, base: str, head: str,
                           paths: tuple[str, ...]) -> tuple[bool, str]:
    """Reject newly added executable examples in ordinary documentation."""
    for path in paths:
        if is_allowlisted_codex_support(path):
            continue
        if not is_allowlisted_doc(path):
            return False, "change outside docs and Codex support allowlists"
        try:
            content = added_lines(repo, base, head, path)
        except (OSError, subprocess.CalledProcessError, UnicodeDecodeError, ValueError) as exc:
            return False, f"documentation diff unavailable or invalid: {exc}"
        if contains_executable_example(content):
            return False, f"added executable example or code block in {path}"
    return True, "changed documentation has no executable examples"


def classify_revisions(repo: Path, event: str, base: str, head: str) -> Classification:
    # Keep publication, scheduled, manual, merge-queue, and other event paths
    # on the full matrix. Documentation-only optimization is PR-only.
    if event != "pull_request":
        return Classification(False, reason=f"{event or 'unknown'} event requires full CI")
    if not base or not head or set(base) == {"0"} or set(head) == {"0"}:
        return Classification(False, reason="missing base or head revision")
    try:
        result = subprocess.run(
            [
                "git", "diff", "--name-status", "-z", "--find-renames",
                "--find-copies", "--no-ext-diff", "--no-textconv", base, head, "--",
            ],
            cwd=repo,
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        paths = parse_name_status_z(result.stdout)
    except (OSError, subprocess.CalledProcessError, UnicodeDecodeError, ValueError) as exc:
        return Classification(False, reason=f"diff unavailable or invalid: {exc}")
    paths_only = classify_paths(paths)
    if not paths_only.docs_only:
        return paths_only
    safe, reason = documentation_is_safe(repo, base, head, paths)
    return Classification(safe, paths, reason)


def write_github_output(path: str, classification: Classification) -> None:
    if not path:
        return
    with open(path, "a", encoding="utf-8") as output:
        output.write(f"docs_only={'true' if classification.docs_only else 'false'}\n")
        output.write(f"changed_paths={json.dumps(classification.paths, ensure_ascii=True)}\n")
        # Keep this summary single-line and avoid copying untrusted path text.
        reason = classification.reason.replace("\n", " ").replace("\r", " ")
        output.write(f"reason={reason}\n")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--event", default=os.environ.get("GITHUB_EVENT_NAME", ""))
    parser.add_argument("--base", default="")
    parser.add_argument("--head", default="")
    parser.add_argument("--repo", default=".")
    parser.add_argument("--github-output", default=os.environ.get("GITHUB_OUTPUT", ""))
    args = parser.parse_args()
    result = classify_revisions(Path(args.repo), args.event, args.base, args.head)
    write_github_output(args.github_output, result)
    print(json.dumps({"docs_only": result.docs_only, "paths": result.paths, "reason": result.reason}))
    return 0


if __name__ == "__main__":
    sys.exit(main())

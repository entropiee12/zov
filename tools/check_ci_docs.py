#!/usr/bin/env python3
"""Run small validators before documentation-only changes may skip CI."""

from __future__ import annotations

import argparse
import json
from pathlib import Path

from ci_changed_paths import is_allowlisted_doc


def validate(paths: list[str], repo: Path) -> list[str]:
    errors: list[str] = []
    if not paths:
        return ["no changed paths were supplied"]
    for name in paths:
        if not is_allowlisted_doc(name):
            errors.append(f"path is outside the documentation allowlist: {name!r}")
            continue
        path = repo / name
        if not path.exists():  # Deletions are valid documentation changes.
            continue
        if path.is_symlink():
            errors.append(f"documentation allowlist path must not be a symlink: {name}")
            continue
        try:
            data = path.read_bytes()
            data.decode("utf-8")
            if b"\0" in data:
                errors.append(f"documentation file contains a NUL byte: {name}")
        except (OSError, UnicodeDecodeError) as exc:
            errors.append(f"cannot validate {name}: {exc}")
    return errors


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--paths-json", required=True)
    parser.add_argument("--repo", default=".")
    args = parser.parse_args()
    try:
        paths = json.loads(args.paths_json)
        if not isinstance(paths, list) or any(not isinstance(item, str) for item in paths):
            raise ValueError("paths must be a JSON array of strings")
    except (json.JSONDecodeError, ValueError) as exc:
        print(f"Invalid changed-path data: {exc}")
        return 1
    errors = validate(paths, Path(args.repo))
    if errors:
        print("Documentation validators failed:")
        for error in errors:
            print(f"- {error}")
        return 1
    print(f"Validated {len(paths)} documentation path(s).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

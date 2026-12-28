#!/usr/bin/env python3
"""Apply a narrow, semantics-preserving fix for SC2181 status tests.

ShellCheck does not rewrite source itself. This helper captures ``$?`` in a
named variable immediately before a conditional, preserving compound checks
and nonzero status values. Other ShellCheck findings stay visible for review.
"""

import re
import sys
from pathlib import Path


STATUS_TEST = re.compile(r'^(\s*if \[ )"?\$\?"?( -(?:eq|ne) [0-9]+ \].*)$')


def fix_text(text):
    lines = text.splitlines(keepends=True)
    changed = False
    for index in range(1, len(lines)):
        match = STATUS_TEST.match(lines[index].rstrip("\r\n"))
        if not match:
            continue
        newline = "\r\n" if lines[index].endswith("\r\n") else "\n"
        indentation = match.group(1)[:-len("if [ ")]
        condition = match.group(1) + '"$shellcheck_status"' + match.group(2)
        lines[index] = f"{indentation}shellcheck_status=$?{newline}{condition}{newline}"
        changed = True
    return "".join(lines), changed


def main(paths):
    changed_paths = []
    for raw_path in paths:
        path = Path(raw_path)
        original = path.read_text(encoding="utf-8")
        updated, changed = fix_text(original)
        if changed:
            path.write_bytes(updated.encode("utf-8"))
            changed_paths.append(str(path))
    for path in changed_paths:
        print(f"Applied safe SC2181 fix: {path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))

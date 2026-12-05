#!/usr/bin/env python3
"""Render one PR comment from the three quality-tool logs."""

import os
from pathlib import Path


def main():
    directory = Path(os.environ["RUNNER_TEMP"])
    statuses = {"success": "Passed", "failure": "Failed", "skipped": "Skipped"}
    tools = (("Uncrustify", "uncrustify"), ("zovfmt", "zovfmt"), ("Cppcheck", "cppcheck"))
    for label, name in tools:
        result = os.environ.get(f"{name.upper()}_RESULT", "")
        print(f"**{label}** — {statuses.get(result, 'Skipped')}\n")
        if name != "cppcheck" and result != "failure":
            continue
        log = directory / f"{name}.log"
        if not log.is_file():
            continue
        with log.open("rb") as stream:
            data = stream.read(8001)
        output = data[:8000].decode("utf-8", errors="replace").rstrip()
        if output:
            # Indent every line so tool output stays literal Markdown.
            print("\n".join(f"    {line}" for line in output.splitlines()))
            print()
        elif result == "success":
            print("No findings.\n")
        if len(data) > 8000:
            print("Output truncated. See the full CI log.\n")
    if os.environ.get("FORMAT_CHANGED") == "true":
        print("The formatters found source changes.\n")


if __name__ == "__main__":
    main()

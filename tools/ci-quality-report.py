#!/usr/bin/env python3
"""Render one PR comment from the quality-tool logs."""

import os
from pathlib import Path


def main():
    directory = Path(os.environ["RUNNER_TEMP"])
    statuses = {"success": "Passed", "failure": "Failed", "skipped": "Skipped"}
    tools = (("Uncrustify", "uncrustify"), ("zovfmt", "zovfmt"), ("Cppcheck", "cppcheck"),
             ("Zovlint", "zovlint"),
             ("CES", "ces"), ("Portability tiers", "portability"),
             ("POSIX portability", "posix"), ("ShellCheck", "shellcheck"))
    classified = {"ces", "portability", "posix", "shellcheck"}
    for label, name in tools:
        result = os.environ.get(f"{name.upper()}_RESULT", "")
        status = statuses.get(result, "Skipped")
        log = directory / f"{name}.log"
        if name == "zovlint" and result == "success" and log.is_file() and log.stat().st_size:
            status = "Findings reported"
        if name in classified and result in {"success", "failure"}:
            code = os.environ.get(f"{name.upper()}_STATUS")
            if name == "shellcheck" and code == "1":
                status = "Manual review findings"
            else:
                status = {"0": "Passed", "1": "Blocking violations",
                          "2": "Checker execution failure"}.get(code, "Checker execution failure")
        print(f"**{label}** — {status}\n")
        if name not in classified | {"cppcheck", "zovlint"} and result != "failure":
            continue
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

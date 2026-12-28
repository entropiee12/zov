#!/usr/bin/env python3
"""Run the pinned Zovlint build against tracked standard-library sources."""

import subprocess
import sys
import tempfile
from pathlib import Path


def main():
    if len(sys.argv) != 3:
        print("usage: check-zovlint.py PATH_TO_ZOVLINT PATH_TO_COMPILER", file=sys.stderr)
        return 2
    executable, compiler = sys.argv[1:]
    tracked = subprocess.run(
        ["git", "ls-files", "-z", "--", "lib/std"],
        check=True,
        stdout=subprocess.PIPE,
    ).stdout
    sources = [path.decode("utf-8") for path in tracked.split(b"\0") if path.endswith(b".zov")]
    if not sources:
        print("Zovlint: no tracked lib/std .zov sources found", file=sys.stderr)
        return 2
    # This pinned Zovlint release invokes the compiler's syntax flags without
    # the `syntax` subcommand. Adapt only that protocol call; all other compiler
    # commands pass through unchanged.
    with tempfile.TemporaryDirectory(prefix="zovlint-compiler-") as directory:
        adapter = Path(directory) / "zov-compiler-adapter"
        adapter.write_text(
            '#!/bin/sh\n'
            'set -eu\n'
            'if [ "${1:-}" = "--view-v3" ]; then\n'
            '    shift\n'
            '    exec "$ZOVLINT_REAL_COMPILER" syntax --view-v3 "$@"\n'
            'fi\n'
            'exec "$ZOVLINT_REAL_COMPILER" "$@"\n',
            encoding="utf-8",
        )
        adapter.chmod(0o700)
        import os

        env = os.environ.copy()
        env["ZOVLINT_REAL_COMPILER"] = str(Path(compiler).resolve())
        result = subprocess.run(
            [executable, "--compiler", str(adapter), "--json", *sources],
            check=False,
            env=env,
        )
    if result.returncode != 0:
        print(f"Zovlint exited with status {result.returncode}", file=sys.stderr)
    return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())

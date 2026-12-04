#!/usr/bin/env python3
"""Format the Zov sources covered by the shared readiness checks."""

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from pr_ready import format_stdlib


def main():
    passed, message = format_stdlib()
    print(message)
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Compare optimized C99 and native compile time and executable size."""

import argparse
import os
import statistics
import subprocess
import tempfile
import time


def run_case(command, output, iterations):
    durations = []
    for _ in range(iterations):
        try:
            os.unlink(output)
        except FileNotFoundError:
            pass
        start = time.perf_counter()
        result = subprocess.run(command + ["-o", output], capture_output=True)
        durations.append(time.perf_counter() - start)
        if result.returncode:
            raise RuntimeError(
                f"command failed ({result.returncode}): {' '.join(command)}\n"
                f"{result.stderr.decode(errors='replace')}"
            )
    return statistics.median(durations), os.path.getsize(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", help="path to the Zov compiler")
    parser.add_argument("source", help="single-file Zov benchmark input")
    parser.add_argument("--iterations", type=int, default=7)
    args = parser.parse_args()
    if not 1 <= args.iterations <= 100:
        parser.error("--iterations must be between 1 and 100")

    cases = [
        ("C99 -O3", [args.compiler, "--backend=c99", "--release", args.source]),
        ("native O0", [args.compiler, "--backend=native", "--native-opt=0",
                       "--no-debug-info", args.source]),
        ("native O1", [args.compiler, "--backend=native", "--native-opt=1",
                       "--no-debug-info", args.source]),
    ]
    with tempfile.TemporaryDirectory(prefix="zov-native-bench-") as temp:
        print(f"median compile time ({args.iterations} iterations); final executable bytes")
        for index, (name, command) in enumerate(cases):
            output = os.path.join(temp, f"case-{index}")
            median, size = run_case(command, output, args.iterations)
            print(f"{name:12} {median * 1000:9.2f} ms  {size:9} bytes")


if __name__ == "__main__":
    main()

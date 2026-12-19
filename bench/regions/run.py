#!/usr/bin/env python3
"""Standalone ENT-54 study. Run after make zovc from the repository root."""
import argparse
import os
from pathlib import Path
import statistics
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def run(*command, **kwargs):
    return subprocess.run(command, cwd=ROOT, check=True, **kwargs)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--vm", action="store_true", help="enable Linux/macOS mmap arm")
    parser.add_argument("--sanitize", action="store_true")
    parser.add_argument("--runs", type=int, default=9)
    args = parser.parse_args()
    if not 1 <= args.runs <= 100:
        parser.error("choose 1..100 runs")
    cc = [os.environ.get("CC", "cc"), "-std=c99", "-O2"]
    if args.sanitize:
        cc += ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
    strict = cc + ["-Wall", "-Wextra", "-pedantic", "-Werror"]
    with tempfile.TemporaryDirectory(prefix="zov-regions-") as directory:
        tmp = Path(directory)
        objects = "ast borrow cimport diag lexer modules parser sema platform native_lower native_ir"
        run(*strict, "-Iinclude", HERE / "select.c",
            *(f"src/{name}.o" for name in objects.split()), "pkg/manifest.o",
            "-lm", "-o", tmp / "select")
        env = dict(os.environ)
        if args.sanitize:
            # Frontend objects use process-lifetime compiler arenas.
            env["ASAN_OPTIONS"] = "detect_leaks=0"
        source = HERE / "probe.zov"
        with source.open() as fixture, (tmp / "plan.inc").open("w") as plan:
            run(tmp / "select", stdin=fixture, stdout=plan, env=env)
        with (tmp / "baseline.c").open("w") as out:
            run("./zovc", "--emit-c", source, stdout=out)
        run(*cc, "-Ilib/std", "-Dmain=zov_entry", "-c", tmp / "baseline.c",
            "-o", tmp / "baseline.o")
        run(*strict, "-I", tmp, HERE / "driver.c", HERE / "timing.c",
            tmp / "baseline.o", "-o", tmp / "check")
        run(tmp / "check")
        calls = {"local": [], "region": []}
        for i in range(args.runs):
            for mode in (reversed(calls) if i % 2 else calls):
                result = run(tmp / "check", mode, capture_output=True, text=True)
                calls[mode].append(float(result.stdout))
        for mode, times in calls.items():
            print(mode, "1M calls median CPU us", statistics.median(times), times)
        modes = ["vector", "bump", "segments"]
        flags = []
        if args.vm:
            flags = ["-DUSE_VM", "-D_DEFAULT_SOURCE", "-D_DARWIN_C_SOURCE"]
            modes.append("stack")
        run(*strict, *flags, HERE / "storage.c", "-o", tmp / "storage")
        samples = {mode: [] for mode in modes}
        metadata = {}
        for i in range(args.runs):
            for mode in modes[i % len(modes):] + modes[:i % len(modes)]:
                output = run(tmp / "storage", mode, capture_output=True, text=True).stdout
                label, calls, size, page, elapsed = output.strip().split(",")
                if label != mode or float(elapsed) < 0:
                    raise RuntimeError(output)
                metadata[mode] = (calls, size, page)
                samples[mode].append(float(elapsed))
        print("mode calls capacity_bytes page_bytes median_cpu_us samples_us")
        for mode in modes:
            print(mode, *metadata[mode], statistics.median(samples[mode]), samples[mode])


if __name__ == "__main__":
    main()

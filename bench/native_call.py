#!/usr/bin/env python3
"""Compare backends on a narrow five-million-call supported-function workload."""
import argparse
import os
from pathlib import Path
import statistics
import tempfile

from cross_language import (combined_metrics, fmt, median_metrics, require_success,
                            run_measured)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler")
    parser.add_argument("--cc", default="clang")
    parser.add_argument("--runs", type=int, default=9)
    args = parser.parse_args()
    if not 3 <= args.runs <= 101 or args.runs % 2 == 0:
        parser.error("--runs must be an odd number from 3 to 101")
    compiler = str(Path(args.compiler).resolve())
    cc = str(Path(args.cc).resolve())
    repo = Path(__file__).resolve().parents[1]
    original = repo / "tests/alias_bounds.zov"
    source_text = original.read_text().split("fn main()")[0]
    driver_text = """#include <stdint.h>\nextern int32_t COPY(int32_t, int32_t);\nint main(void) {\n for (int32_t i=0; i<5000000; ++i) if (COPY(-i,i)!=i) return 1;\n return 0;\n}\n"""
    print("## narrow supported-call workload")
    with tempfile.TemporaryDirectory(prefix="zov-native-call-", dir=repo / "bench") as temp:
        root = Path(temp)
        source, driver = root / "copy.zov", root / "driver.c"
        source.write_text(source_text); driver.write_text(driver_text)
        configs = (("C99 default", "c99", None), ("C99 release", "c99", None),
                   ("native O0", "native", "0"), ("native O1", "native", "1"))
        builds, binaries, samples = {}, {}, {}
        for label, backend, opt in configs:
            build_measures, binary = [], root / (label.replace(" ", "-") + ".bin")
            failed = False
            for rep in range(1, args.runs + 1):
                try:
                    stages = []
                    if backend == "c99":
                        emitted = root / "fixture.c"
                        rc, code, err, emit_metric, timeout = run_measured([compiler, "--emit-c"] + (["--release"] if label == "C99 release" else []) + [original])
                        if timeout or err or rc != 0:
                            raise RuntimeError(f"emission failed: {timeout or err.decode(errors='replace') or f'exit {rc}'}")
                        emitted.write_bytes(code); stages.append(emit_metric)
                        obj = root / "fixture.o"
                        stages.append(require_success([cc, "-std=c99", "-O2", "-Dmain=fixture_main", "-c", emitted, "-o", obj]))
                        symbol = "zov_copy"
                    else:
                        obj = root / "native.o"
                        stages.append(require_success([compiler, "--backend=native", "--no-debug-info",
                                                       f"--native-opt={opt}", "--emit-obj", source, "-o", obj],
                                                      allow_stderr=True))
                        symbol = "copy"
                    stages.append(require_success([cc, "-std=c99", "-O2", "-DCOPY=" + symbol,
                                                   driver, obj, "-o", binary],
                                                  allow_stderr=(backend == "native")))
                    build_measures.append(combined_metrics(stages))
                except Exception as exc:
                    print(f"WARNING workload=alias_bounds-copy target={label} phase=build status={str(exc)[:300]} attempt={rep}/{args.runs}")
                    failed = True
            if not failed:
                builds[label] = (median_metrics(build_measures), binary.stat().st_size)
                binaries[label] = binary; samples[label] = []
        names = list(binaries)
        for run in range(args.runs):
            order = names[run % len(names):] + names[:run % len(names)] if names else []
            for label in order:
                rc, out, err, metric, timeout = run_measured([binaries[label]])
                if rc != 0 or out or err or timeout:
                    print(f"WARNING workload=alias_bounds-copy target={label} phase=run status={str(timeout or f'exit {rc}: {err[:200]!r}')} attempt={run+1}/{args.runs}")
                    samples[label] = []
                    binaries.pop(label, None)
                else:
                    samples[label].append(metric)
        print("| Target | Build median | Run median | Binary bytes |")
        print("| --- | --- | --- | ---: |")
        for label, (build, size) in builds.items():
            print(f"| {label} | {fmt(build)} | {fmt(median_metrics(samples[label])) if len(samples[label]) == args.runs else 'omitted after run failure'} | {size} |")
        print("Artifacts at peak: " + str(sum(p.stat().st_size for p in root.rglob("*") if p.is_file())) + " B")


if __name__ == "__main__":
    main()

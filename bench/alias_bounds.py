#!/usr/bin/env python3
"""Compare a separately linked fixed-array copy on hosted native targets."""
import argparse
from pathlib import Path
import statistics
import subprocess
import tempfile

DRIVER = """
#include <stdint.h>
#include <stdio.h>
#include <time.h>
extern int32_t COPY(int32_t, int32_t);
int main(void) {
    clock_t start = clock();
    for (int32_t i = 0; i < 5000000; ++i)
        if (COPY(-i, i) != i) return 1;
    clock_t end = clock();
    if (start == (clock_t)-1 || end < start) return 2;
    printf("%.0f\\n", 1000000.0 * (end - start) / CLOCKS_PER_SEC);
    return 0;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler")
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    fixture = Path(__file__).resolve().parents[1] / "tests/alias_bounds.zov"
    cc = [args.cc, "-std=c99", "-O2"]
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        driver = root / "driver.c"
        driver.write_text(DRIVER)
        native = root / "copy.zov"
        native.write_text(fixture.read_text().split("fn main()")[0])
        samples = {"debug": [], "release": [], "native0": [], "native1": []}
        for mode in samples:
            obj = root / "copy.o"
            if mode.startswith("native"):
                subprocess.run([args.compiler, "--backend=native", "--no-debug-info",
                                "--native-opt=" + mode[-1], "--emit-obj", native,
                                "-o", obj], check=True)
                symbol = "copy"
            else:
                flags = ["--release"] if mode == "release" else []
                code = subprocess.check_output([args.compiler, "--emit-c", *flags, fixture])
                subprocess.run(cc + ["-Dmain=fixture_main", "-x", "c", "-c", "-",
                                     "-o", obj], input=code, check=True)
                symbol = "zov_copy"
            subprocess.run(cc + ["-DCOPY=" + symbol, driver, obj, "-o", root / mode],
                           check=True)
        modes = list(samples)
        for i in range(8):
            shift = i % len(modes)
            for mode in modes[shift:] + modes[:shift]:
                samples[mode].append(int(subprocess.check_output([root / mode])))
        for mode, times in samples.items():
            print(mode, "CPU us, median", statistics.median(times), times)


if __name__ == "__main__":
    main()

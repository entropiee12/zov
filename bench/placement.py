#!/usr/bin/env python3
"""Compare logical array allocations in emitted C and process peak RSS."""
import argparse
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import tempfile

SOURCE = """fn pick(xs: []i32) i32 = { return xs[2]; };
export fn probe(a: i32, b: i32) i32 = {
    let data: [4]i32 = [a, b, a, b];
    return pick(data[0..4]) + data[3];
};
fn main() i32 = { return 0; };
"""
DRIVER = """#include <stdint.h>
extern int32_t zov_probe(int32_t, int32_t);
int main(void) {
    for (int i = 0; i < 1000000; ++i)
        if (zov_probe(i, 42 - i) != 42) return 1;
    return 0;
}
"""


def peak(binary):
    pid = os.posix_spawn(str(binary), [str(binary)], os.environ)
    _, status, usage = os.wait4(pid, 0)
    if status:
        raise RuntimeError(f"incorrect result or abnormal exit: {status}")
    return usage.ru_maxrss / (1024 if sys.platform == "darwin" else 1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler")
    parser.add_argument("--iterations", type=int, default=7)
    parser.add_argument("--opt", choices=["0", "2"], default="0")
    args = parser.parse_args()
    if not 1 <= args.iterations <= 100 or sys.platform not in ("darwin", "linux"):
        parser.error("use 1..100 iterations on macOS or Linux")
    cc = [os.environ.get("CC", "cc"), "-std=c99", "-O" + args.opt]
    with tempfile.TemporaryDirectory(prefix="zov-placement-") as temp:
        root = Path(temp)
        source = root / "probe.zov"
        source.write_text(SOURCE)
        driver = root / "driver.c"
        driver.write_text(DRIVER)
        for mode, flags in (("default", []), ("release", ["--release"])):
            code = subprocess.check_output(
                [args.compiler, "--emit-c", *flags, source], text=True)
            # One straight-line call per iteration. Count logical storage
            # before host CC optimization, never infer heap traffic from RSS.
            count = len(re.findall(r"int32_t zv_data\[4\] =", code))
            if count != int(mode == "default"):
                raise RuntimeError(f"unexpected {mode} array count: {count}")
            cfile, obj, binary = root / "probe.c", root / "probe.o", root / mode
            cfile.write_text(code)
            subprocess.run(cc + ["-Dmain=probe_main", "-c", cfile, "-o", obj], check=True)
            subprocess.run(cc + [driver, obj, "-o", binary], check=True)
            samples = [peak(binary) for _ in range(args.iterations)]
            print(f"{mode}: {count * 1000000} logical arrays, "
                  f"median peak RSS {statistics.median(samples)} KiB, samples {samples}")


if __name__ == "__main__":
    main()

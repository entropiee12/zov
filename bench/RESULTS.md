# Compiler benchmark results

Local results measured on 2026-12-27. These checked loops and a small call workload are microbenchmarks; they do not rank languages or predict application performance.

## Host and tools

- Intel Core i7-1068NG7 at 2.30 GHz, x86-64 macOS 26.7.5, 32 GiB RAM.
- Zov `0.10.0`, source revision `90226307a76341ef83bc3aa6a36c3d1bd90bccb5`, built with embedded TinyCC (`0.9.28rc`, vendor revision `e23dabed154a8495f3ac1ff3cc9d04fa1c207893`). C99 tests set `ZOV_CC` to a nonexistent compiler path so a fallback cannot silently succeed.
- Apple Clang `17.0.0`; genuine Homebrew GCC `16.2.0` at `/usr/local/opt/gcc/bin/gcc-16` (not `/usr/bin/gcc`, which is Apple Clang here).
- Rust `1.100.0`; Lean `4.37.1`; Goose `v2026.6`.
- Official Lean and Goose macOS x86-64 archives were unpacked in `/private/tmp/zov-bench-toolchains`, with no global installation. Their SHA-256 checks were Lean `ec5de78c1ee5749b68de230e7181211d99ab79517b674d63f05ddeee94682b27` and Goose `142fe45993e7d856431daf7d39fb89b9ab3f686433d08a5d9903990e388ab359`.

## Shared workloads

Both fixtures run two million iterations and check the same integer result in each language implementation. `integer_sum` accumulates the low 10 bits of `17*i + 23`; `dot_product` accumulates `((17*i+5)&31) * ((13*i+11)&15)`. Nine clean builds and nine rotated executable runs were measured per row. All successful programs exited zero with empty stdout and stderr. Build medians are process elapsed times; for Zov emitted C, emission and external C compilation are separate rows. Lean proof/elaboration is separate from generated-C build and runtime.

Zov, C, Rust, and Goose use 32-bit integers for these fixtures; Lean uses `UInt32`. The Linux-only Blood fixtures use an explicitly typed `i64` range and accumulator. Both expected totals are below the signed 32-bit limit, and Blood's checked executable returned success for the same totals.

Zov, C, Rust, and Goose use 32-bit integers for these fixtures; Lean uses `UInt32`. The Linux-only Blood fixtures use an explicitly typed `i64` range and accumulator. Both expected totals are below the signed 32-bit limit, and Blood's checked executable returned success for the same totals.

| Workload | Target | Build elapsed (ms) | Run elapsed (ms) | Run user (ms) | Run system (ms) | Run CPU | Run peak RSS (KiB) | Executable (B) |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| integer_sum | Zov C99 / embedded TinyCC | 289.484 | 86.012 | 29.740 | 21.379 | 60.1% | 3,796 | 36,320 |
| integer_sum | Zov C source emission | 67.262 | — | — | — | — | — | 1,052 C bytes |
| integer_sum | Zov emitted C / Clang 17 | 402.356 | 66.706 | 20.576 | 21.691 | 61.1% | 3,796 | 4,272 |
| integer_sum | Zov emitted C / GCC 16 | 1,010.446 | 71.563 | 21.100 | 22.195 | 59.8% | 3,772 | 4,272 |
| integer_sum | Handwritten C99 / Clang 17 | 421.279 | 65.882 | 20.566 | 21.392 | 62.7% | 3,788 | 4,272 |
| integer_sum | Handwritten C99 / GCC 16 | 1,396.968 | 69.857 | 20.903 | 21.197 | 60.1% | 3,780 | 4,272 |
| integer_sum | Rust 1.100.0 | 1,367.092 | 68.161 | 21.554 | 22.077 | 62.8% | 3,796 | 404,064 |
| integer_sum | Lean proof/elaboration (separate) | 1,403.739 | — | — | — | — | — | 231 source bytes |
| integer_sum | Lean generated C / `leanc` | 4,179.787 | 116.946 | 46.477 | 26.596 | 63.7% | 6,056 | 2,828,144 |
| integer_sum | Goose v2026.6 / Clang 17 | 2,424.813 | 68.683 | 20.976 | 22.048 | 59.3% | 3,788 | 14,472 |
| dot_product | Zov C99 / embedded TinyCC | 360.550 | 70.856 | 25.510 | 18.786 | 63.5% | 3,808 | 36,320 |
| dot_product | Zov C source emission | 90.738 | — | — | — | — | — | 1,207 C bytes |
| dot_product | Zov emitted C / Clang 17 | 470.640 | 66.895 | 18.294 | 19.264 | 58.3% | 3,792 | 4,272 |
| dot_product | Zov emitted C / GCC 16 | 1,122.567 | 60.918 | 18.586 | 18.313 | 59.9% | 3,784 | 4,272 |
| dot_product | Handwritten C99 / Clang 17 | 413.512 | 60.346 | 17.646 | 18.594 | 59.4% | 3,792 | 4,272 |
| dot_product | Handwritten C99 / GCC 16 | 1,239.555 | 61.840 | 18.825 | 17.976 | 59.7% | 3,796 | 4,272 |
| dot_product | Rust 1.100.0 | 1,298.339 | 61.133 | 18.435 | 17.787 | 58.1% | 3,800 | 404,064 |
| dot_product | Lean proof/elaboration (separate) | 1,137.718 | — | — | — | — | — | 303 source bytes |
| dot_product | Lean generated C / `leanc` | 3,374.065 | 106.280 | 48.270 | 23.265 | 66.9% | 6,048 | 2,828,144 |
| dot_product | Goose v2026.6 / Clang 17 | 1,830.232 | 56.399 | 17.338 | 17.698 | 62.6% | 3,784 | 14,472 |

Temporary build artifacts at each workload's measured peak were **5,362,132 B** (`integer_sum`) and **5,365,142 B** (`dot_product`). Build RSS is the process high-water mark; Lean's generated-C build combines C generation and `leanc` elapsed/CPU values and reports the larger stage RSS. Executable sizes exclude shared operating-system libraries.

## Zov native attempts on the shared workloads

The runner attempts Zov native compilation on every build repetition for every shared workload. Neither mutable loop is currently accepted by the native backend. All nine attempts per workload reported the same compiler diagnostic; the failed row has no timing, and the other compiler rows completed:

```text
workload=integer_sum target=Zov native O1 phase=build status=exit 1: native mutable-local lowering requires assignments, conditionals, and returns (9/9 attempts)
workload=dot_product target=Zov native O1 phase=build status=exit 1: native mutable-local lowering requires assignments, conditionals, and returns (9/9 attempts)
```

The five-million-call fixture below is a separate, supported function-shape comparison. It is intentionally narrow and should not be treated as a representative program benchmark.

## Native-supported call fixture

[`native_call.py`](native_call.py) builds `copy(a,b)` from [`tests/alias_bounds.zov`](../tests/alias_bounds.zov) and uses a common C driver to check five million calls. All four binaries exited zero with identical empty stdout/stderr. Build and run rows are nine-run medians; C99 build time includes Zov C emission, Clang compilation, and linking.

| Target | Build elapsed (ms) | Run elapsed (ms) | Run user (ms) | Run system (ms) | Run CPU | Run peak RSS (KiB) | Executable (B) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| C99 default | 808.865 | 87.417 | 33.346 | 20.295 | 61.6% | 3,792 | 4,448 |
| C99 release | 806.517 | 88.050 | 34.191 | 20.275 | 59.7% | 3,792 | 4,448 |
| Native O0 | 475.100 | 262.846 | 113.360 | 22.900 | 52.9% | 3,776 | 4,384 |
| Native O1 | 608.266 | 94.446 | 36.108 | 21.350 | 61.6% | 3,780 | 4,384 |

Temporary artifacts at peak: **22,993 B**.

The nonfatal native-call build path was also exercised with a temporary compiler wrapper returning exit 17 for native compilation. The runner printed each warning and still completed both C99 rows; the wrapper and temporary build directory were removed afterward.

## Measurement notes and limits

- Each process measurement uses Unix `wait4`: elapsed wall time, user CPU, system CPU, and peak RSS. macOS reports `ru_maxrss` in bytes; Linux reports KiB. Tables normalize RSS to KiB. CPU utilization is `(user + system) / elapsed` and can vary with scheduling. Process startup is included.
- The compilers use their normal optimized settings: Clang/GCC `-O3`, Rust `-O`, Lean `leanc -O3`, Goose `-O2` with its C backend, and TinyCC's embedded defaults. These are different optimization pipelines. The Zov-emitted C row excludes its separately reported emission stage; add that stage for end-to-end build cost.
- Zov native failures and local Blood unavailability are warnings rather than fatal errors. No timings are displayed for failed native builds. Blood is not available as a local Intel macOS target; the manual Linux workflow pins Blood v0.0.24 and reports its results in the Actions artifact.
- These loops do not measure allocation, I/O, proof-heavy, or application behavior. Binary size counts the executable file, not linked system libraries.

## Separate Linux Actions spot run

Manual run [52067467481](https://github.com/entropiee12/zov/actions/runs/52067467481) measured the Linux x86-64 subset with three repetitions. This is separate from the nine-run macOS table above. It verified Rust `1.100.0`, Lean `4.37.1`, Goose `v2026.6`, and Blood `0.0.24`; both Blood workloads built and passed their result checks. The downloadable artifact on that run contains the full build/run elapsed time, CPU, RSS, executable-size, native-warning, and temporary-artifact figures.

| Workload | Target | Build elapsed (ms) | Run elapsed (ms) | Executable (B) |
| --- | --- | ---: | ---: | ---: |
| integer_sum | Zov C99 / embedded TinyCC | 10.860 | 10.783 | 3,771 |
| integer_sum | Zov emitted C / Clang 18 | 113.489 (+10.872 C emission) | 5.707 | 15,888 |
| integer_sum | Rust 1.100.0 | 78.230 | 5.681 | 4,485,496 |
| integer_sum | Lean generated C / `leanc` | 641.387 | 16.102 | 6,101,760 |
| integer_sum | Goose v2026.6 / Clang 18 | 291.308 | 5.838 | 18,232 |
| integer_sum | Blood 0.0.24 | 1,124.927 | 5.726 | 102,360 |
| dot_product | Zov C99 / embedded TinyCC | 10.759 | 10.837 | 3,795 |
| dot_product | Zov emitted C / Clang 18 | 77.513 (+10.817 C emission) | 5.700 | 15,888 |
| dot_product | Rust 1.100.0 | 77.704 | 5.763 | 4,485,688 |
| dot_product | Lean generated C / `leanc` | 606.713 | 31.165 | 6,102,016 |
| dot_product | Goose v2026.6 / Clang 18 | 280.090 | 5.870 | 18,232 |
| dot_product | Blood 0.0.24 | 1,135.590 | 5.772 | 102,360 |

## Separate Linux Actions spot run

Manual run [52067467481](https://github.com/entropiee12/zov/actions/runs/52067467481) measured the Linux x86-64 subset with three repetitions. This is separate from the nine-run macOS table above. It verified Rust `1.100.0`, Lean `4.37.1`, Goose `v2026.6`, and Blood `0.0.24`; both Blood workloads built and passed their result checks. The downloadable artifact on that run contains the full build/run elapsed time, CPU, RSS, executable-size, native-warning, and temporary-artifact figures.

| Workload | Target | Build elapsed (ms) | Run elapsed (ms) | Executable (B) |
| --- | --- | ---: | ---: | ---: |
| integer_sum | Zov C99 / embedded TinyCC | 10.860 | 10.783 | 3,771 |
| integer_sum | Zov emitted C / Clang 18 | 113.489 (+10.872 C emission) | 5.707 | 15,888 |
| integer_sum | Rust 1.100.0 | 78.230 | 5.681 | 4,485,496 |
| integer_sum | Lean generated C / `leanc` | 641.387 | 16.102 | 6,101,760 |
| integer_sum | Goose v2026.6 / Clang 18 | 291.308 | 5.838 | 18,232 |
| integer_sum | Blood 0.0.24 | 1,124.927 | 5.726 | 102,360 |
| dot_product | Zov C99 / embedded TinyCC | 10.759 | 10.837 | 3,795 |
| dot_product | Zov emitted C / Clang 18 | 77.513 (+10.817 C emission) | 5.700 | 15,888 |
| dot_product | Rust 1.100.0 | 77.704 | 5.763 | 4,485,688 |
| dot_product | Lean generated C / `leanc` | 606.713 | 31.165 | 6,102,016 |
| dot_product | Goose v2026.6 / Clang 18 | 280.090 | 5.870 | 18,232 |
| dot_product | Blood 0.0.24 | 1,135.590 | 5.772 | 102,360 |

## Reproduce locally

Build Zov with embedded TinyCC. Install or unpack the compiler toolchains locally, then pass their paths:

```sh
make USE_LIBTCC=1 zovc
python3 bench/cross_language.py ./zov \
  --cc /usr/bin/clang \
  --gcc /usr/local/opt/gcc/bin/gcc-16 \
  --rustc /usr/local/bin/rustc \
  --lean /path/to/lean/bin/lean \
  --leanc /path/to/lean/bin/leanc \
  --goose /path/to/goose \
  --blood /path/to/blood \
  --runs 9
python3 bench/native_call.py ./zov --cc /usr/bin/clang --runs 9
```

The harnesses use Python's standard library only and support macOS/Linux `wait4`. Generated build files live in temporary directories under `bench/` and are removed after each run.

## Manual GitHub Actions run

The [manual benchmark workflow](../.github/workflows/benchmarks.yml) has only a `workflow_dispatch` trigger. Choose **Run workflow** on GitHub to build the supported Linux subset, verify pinned toolchain archives, and download the Markdown report artifact. The workflow does not edit this README or publish results.

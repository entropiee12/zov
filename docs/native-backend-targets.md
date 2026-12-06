# Native backend target matrix

The native backend is opt-in with `--backend=native`. It supports the hosted
scalar subset documented in [the IR notes](native-ir.md). The regular C99
backend remains the default.

| Host target | C ABI | Object format | Linker | Validation |
| --- | --- | --- | --- | --- |
| Linux x86-64 | System V AMD64 | ELF64 | System C driver | Verified in ENT-39 CI run 316 |
| Linux AArch64 | AAPCS64 | ELF64 | System C driver | Verified in ENT-39 CI run 316 |
| macOS Intel x86-64 | System V AMD64 | 64-bit Mach-O | Apple Clang driver | Verified in ENT-39 CI run 316 |
| macOS Apple Silicon ARM64 | Apple AArch64 ABI | 64-bit Mach-O | Apple Clang driver | Verified in ENT-39 CI run 316 |

The backend currently supports `i32` arguments and returns, integer constants,
addition, subtraction, signed comparisons, conditional branches, local calls,
and fixed C calls with only C `int` parameters and return. It uses up to six
integer arguments. Aggregates, floating point, variadics, freestanding code,
Windows, and BSD targets are unsupported.

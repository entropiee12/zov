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
| Windows x86-64 | Microsoft x64 ABI | AMD64 COFF / PE executable | MinGW-w64 GCC or compatible Clang driver | Verified by the Windows native-target CI check |

The backend currently supports `i32` arguments and returns, integer constants,
addition, subtraction, multiplication, signed comparisons, conditional
branches, mutable scalar locals, local calls, and fixed C calls with only C
`int` parameters and return. It uses up to six integer arguments. Windows x64
uses RCX, RDX, R8, and R9 for the first four arguments, 8-byte stack slots for
the next two, and the required 32-byte caller home area. `main` and exported
functions are external COFF symbols; internal functions are local symbols.

Windows native output currently requires a Windows x86-64 compiler build and a
MinGW-w64 GCC or compatible Clang linker available through `ZOV_CC` or `PATH`.
Windows COFF debug information and PE unwind metadata are not emitted yet, so
stack walks, structured exception handling, or C++ exceptions must not cross a
native-generated frame. ARM64 Windows, aggregates, floating point, variadics,
freestanding code, and BSD targets are not supported.

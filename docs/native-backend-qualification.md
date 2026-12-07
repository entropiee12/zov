# Native backend qualification

## Current result

The native backend now passes differential checks for the hosted scalar subset
on the Linux x86-64 development runner. The suite compares the permanent C99
backend with native O0 and O1 objects for signed `i32` addition, subtraction,
and multiplication, `<` and `==` branches, immutable local chains, mutable
local assignments across an `if` join, direct calls, fixed C `abs` calls, and
exported functions called through the host C ABI. The six-argument fixture
exercises the maximum currently supported integer argument count. Small
score-classification and `std::math::min` programs also build and run through
all three paths. The standard-library fixture exercises direct calls to a
module function with a fixed `i32` signature and both outcomes of its return
branch.

The differential arithmetic cases keep every intermediate result within the
signed `i32` range. Signed overflow remains unqualified; the native machine
instructions wrap while C99 signed overflow is undefined, so this report makes
no parity claim for overflowing inputs.

The negative fixtures confirm that the C99 frontend accepts programs using
compound assignment or division while native lowering rejects them before an
object is written. Simple assignment to mutable i32 locals is supported,
including across basic conditional joins. This boundary prevents unsupported
code from silently generating incomplete machine code.

This is a qualification of the implemented scalar subset and one
standard-library-backed example, not evidence that the native backend can
compile the standard library generally. Module calls are accepted only when
their signatures use fixed `i32` parameters and return values and their bodies
lower within the existing subset; unsupported module functions are rejected
before an object is written. For example,
`tests/01_arith.zov` builds and exits with status 42 through C99 and native O0/O1.
Loops, compound assignment, aggregates, strings, pointers, and most
standard-library code remain outside the native subset. ENT-44 and ENT-45
can begin with this representative scalar-backed standard-library check. Broader
standard-library coverage, including loops, aggregates, strings, pointers, and
runtime behavior, remains a separate qualification task. The differential
suite runs on Linux x86-64/AArch64 and macOS x86-64/ARM64. Windows x86-64 has
a supported PE/COFF target validated separately in CI, but Windows is not yet
part of this differential suite. FreeBSD remains unsupported as a native
target.

ENT-44's allocator and container paths remain outside this qualified subset:
allocation, pointer, slice, and aggregate module calls must fail native
lowering until the backend supports them. `tests/native_qualification.sh`
keeps a C99-accepted allocator call as an explicit native-rejection fixture;
the scalar `std::math::min` program remains the current supported std-module
differential case.

## Performance sample

`bench/native_compile.py` was run for seven iterations on Linux x86-64 using
`tests/native_qualification_app.zov`. The reported time is the median compile
time; size is the final linked executable size.

| Path | Median compile time | Executable size |
| --- | ---: | ---: |
| C99 `-O3` | 51.19 ms | 15,864 bytes |
| Native O0 | 25.40 ms | 15,632 bytes |
| Native O1 | 23.51 ms | 15,632 bytes |

This small scalar program is useful for a repeatable smoke comparison, but it
does not represent a full application or the standard library. These figures
are host- and toolchain-specific and should not be treated as a general native
performance claim.

## Sanitizers and platform coverage

The repository's `ZOV_SANITIZE=1 bash tests/run.sh` run compiles C99-emitted test programs under
ASan/UBSan. The current native subset has no source-level pointer, aggregate,
or allocation operations for those sanitizers to instrument, and the emitted
machine-code bytes are not sanitizer-instrumented. Native runtime sanitizer
coverage is therefore not applicable to this subset yet.

Existing CI validates ELF on Linux x86-64 and AArch64, Mach-O on macOS x86-64
and ARM64, and PE/COFF on Windows x86-64. The differential/ABI suite runs on
Linux x86-64/AArch64 and macOS x86-64/ARM64; Windows-specific differential
coverage remains future work. FreeBSD remains unsupported as a native target;
C99 remains the portable backend.

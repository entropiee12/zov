# Native backend qualification

## Current result

The native backend now passes differential checks for the hosted scalar subset
on Linux x86-64. The suite compares the permanent C99 backend with native O0
and O1 objects for signed `i32` addition, subtraction, and multiplication, `<` and `==`
branches, immutable local chains, direct calls, fixed C `abs` calls, and exported functions called
through the host C ABI. The six-argument fixture exercises the maximum currently
supported integer argument count. A small score-classification program also
builds and runs through all three paths.

The differential arithmetic cases keep every intermediate result within the
signed `i32` range. Signed overflow remains unqualified; the native machine
instructions wrap while C99 signed overflow is undefined, so this report makes
no parity claim for overflowing inputs.

The negative fixtures confirm that the C99 frontend accepts programs using
mutable locals or division while native lowering rejects them before an object
is written. Straight-line functions now support immutable i32 local chains.
This boundary prevents unsupported code from silently generating incomplete
machine code.

This is a qualification of the implemented scalar subset, not evidence that the
native backend can compile the standard library. For example,
`tests/01_arith.zov` builds and exits with status 42 through C99, while native
lowering rejects its mutable local and conditional update. Immutable local
chains and multiplication are covered in the scalar differential suite, but
the whole fixture remains blocked by mutation and control-flow value merging.
Loops, mutable locals, aggregates, strings, pointers, and most
standard-library code remain outside the native subset. ENT-44 and ENT-45
should stay gated until representative standard-library applications pass
differential checks on every supported target.

## Performance sample

`bench/native_compile.py` was run for seven iterations on Linux x86-64 using
`tests/native_qualification_app.zov`. The reported time is the median compile
time; size is the final linked executable size.

| Path | Median compile time | Executable size |
| --- | ---: | ---: |
| C99 `-O3` | 55.72 ms | 15,864 bytes |
| Native O0 | 20.58 ms | 15,632 bytes |
| Native O1 | 21.66 ms | 15,632 bytes |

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

Existing CI validates ELF on Linux x86-64 and AArch64 and Mach-O on macOS
x86-64 and ARM64. The new differential/ABI suite should run in that same matrix
before this qualification is treated as complete. Windows and FreeBSD remain
unsupported native targets; C99 remains the portable backend.

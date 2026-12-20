# Standard library C dependency inventory and migration design

ENT-43 tracks the inventory and migration design. ENT-45 covers hosted I/O,
filesystem, environment, process, and sleep behavior. ENT-46 covers the
remaining math, splitting and runtime boundaries.

This is a source inventory of the standard-library and generated-support
surfaces at the current repository tree. It describes current dependencies;
it does not claim that all target combinations have equivalent behavior. The
migration sequence identifies which behavior still needs native backend
qualification or explicit API and ownership decisions.

## Current layers

There are four distinct C/platform surfaces. Keeping them separate avoids
mistaking “the standard library is written in Zov” for “programs need no C
runtime.”

1. **Zov library modules** in `lib/std/` contain most algorithms and
   expose the user-facing APIs.
2. **Private C imports** in those modules bind to ISO C library calls or
   `lib/std/zov_compat.h`. The C import preprocessor resolves these headers
   with the selected host C compiler. Import aliases stay module-private.
3. **Compiler-generated hosted support** in `src/codegen.c` implements
   `String`, ordinary `io::print`/`println`, `env` startup access, and panic
   reporting. These paths bypass some module bodies and directly emit C
   library calls.
4. **Compiler and package manager implementation** in `src/*.c` and `pkg/*.c`
   has separate hosted dependencies. Those are build
   tool dependencies, not standard-library dependencies, and should not be
   swept into a library rewrite accidentally.

Freestanding output is a separate contract in `runtime/zov_rt.h`: generated
C has no libc or startup code, and the platform supplies `zov_panic` plus
allocator hooks when owned strings are used. User C imports remain an
explicit user/platform FFI responsibility.

## Module inventory

| Module / surface | Public behavior | Current C or platform dependency | Hosted / freestanding status |
|---|---|---|---|
| `std::str` | `eq`, `startswith`, `endswith`, `findbyte`, `trim`; zero-copy views | No module C imports. Generated string comparisons may call `memcmp`. | Pure queries are available in both modes. |
| `std::math` | Integer and floating-point helpers, random integers | Zov implements comparisons, clamping, absolute values, rounding, square root and random range selection. The host supplies `rand`, `RAND_MAX` and libm's `pow`, `sin`, `cos`, `tan`. | All helpers except those four libm functions and `randint` work freestanding. |
| `std::mem` | `drop`, typed `alloc`, `reallocbuf`, `freeptr` | Private `zov_alloc.h` adapter for allocation and release. Hosted implementation uses the C allocator; freestanding targets provide runtime hooks. Allocation failure uses the language assertion panic. | Hosted by default; freestanding allocation requires platform hooks. Hosted hooks are injectable in tests. |
| `std::vec` | Generic growable vector, slices, insertion/removal and destruction | Depends on `std::mem`; owns a resizable buffer and destroys owned elements. Bounds failures use the language assertion panic. Algorithms are in Zov. | Hosted only through allocator dependency. |
| `std::map` | Generic open-addressed map, owned String keys, borrowed `str` lookups | Depends on `std::mem`; hashing, probing and table logic are Zov/compiler-generated. Invalid required lookups and invariant failures use the language assertion panic. | Hosted only through allocator dependency. |
| `std::arena` | Bump allocator, reset and free | Backing storage uses `std::mem`; bump allocation and alignment logic are Zov. | Hosted only through allocator dependency. Reset does not destroy values placed in the arena. |
| `std::io` | `readline`, `print`, `println`, `flush` | Zov handles line assembly and ownership. `zov_compat.h` reads a descriptor. Ordinary print calls use compiler-generated `stdio` output. The module uses `<stdio.h>` for the fallback and flush. | Hosted only. |
| `std::fs` | Whole-file read/write, existence/type checks, create/remove/rename | Zov handles paths, sizing, transfer checks and cleanup. `<stdio.h>` provides streams. `zov_compat.h` provides path operations and classifies files using `stat` or `_stat64`. | Hosted only. |
| `std::env` | Arguments, environment lookup/mutation, cwd and chdir | Compiler-generated startup and lookup helpers. `zov_compat.h` handles mutation and working-directory calls. Zov validates names and owns temporary storage. | Hosted only. `get` borrows environment storage and `getstr` copies it. |
| `std::time` | Sleep by seconds or milliseconds | Zov checks the range and splits durations. `zov_compat.h` uses POSIX `nanosleep` or Windows `Sleep`. | Hosted only. |
| `std::proc` | Run a program with an argument slice and wait for exit | Zov constructs and releases argv. `zov_compat.h` uses POSIX `posix_spawnp` and `waitpid`, or CRT quoting and `_spawnvp` on Windows. | Hosted only. No shell is invoked. |
| `std::strsplit` | `splitbyte`, `lines`, returning `Vec[str]` | Depends on `std::vec` and therefore `std::mem`; splitting logic is Zov. | Hosted only through allocator dependency. |
| Core `String` support | Owned strings, conversion, concatenation, destruction | Emitted by `src/codegen.c`; hosted path uses `realloc`, `free`, `memcpy`, `strlen`, `fprintf`, and `abort` as needed. Freestanding owned strings use `zov_rt_realloc`/`zov_rt_free`. | Hosted by default; constrained `fromowned` support exists freestanding. |
| Core panic and printing | Bounds/unwrap/assert diagnostics, `print`/`println` | Hosted generated C uses `stdio` and `abort`; freestanding panic calls `zov_panic`. | Different hosted and freestanding implementations. |

### Compatibility shim surface

`lib/std/zov_compat.h` is the current cross-platform adapter used by hosted
library modules. Its wrappers cover file/path helpers, directory access,
process creation/waiting, environment mutation, sleep, descriptor read,
cwd/chdir, command pipes, system exit, readlink, close/unlink, and temporary
files. The `_WIN32` branch includes Windows/CRT headers; the other branch
uses POSIX headers and APIs. The shim is C, not a stable Zov platform ABI.

The package manager also calls the private file and directory adapters.
The names `zov_fs_rename` and `zov_env_chdir` keep their C symbols distinct
from the generated functions when `fs.zov` or `env.zov` is tested as an
entry module.

`src/platform.c` and `include/platform.h` are a separate adapter for the
compiler executable itself (executable path, process environment, path
operations, and running generated programs). They should not be confused
with `zov_compat.h` or included wholesale in the standard-library rewrite.

## Hosted behavior and remaining limits

See [hosted I/O and platform services](stdlib.md#hosted-io-and-platform-services)
for the public error payloads, ownership rules and byte-string restrictions.
The hosted C99 implementation keeps these decisions in Zov.

- The internal `std::internal::hoststr` helper copies the exact input slice
  and adds a terminator. Paths can include one final zero for callers such
  as zovfmt. Arguments and environment strings reject all zero bytes.
  Encoding remains host-defined. Temporary copies are released on every
  normal and error return, including partially constructed argument lists.
- Filesystem reads require a seekable stream and a size representable by
  `ftell` and the destination buffer. A transfer or flush error takes
  precedence over a subsequent close error. Zov releases failed reads
  and closes each opened stream once. Boolean predicates expose no OS error.
- The generated lookup helpers have a 4096-byte buffer. Zov rejects names
  longer than 4095 bytes before lookup or mutation. `cwd` retries only
  when the host reports insufficient space, doubling from 256 bytes up to
  1 MiB. Setting an empty value retains the host's semantics (`_putenv_s`
  removes the variable on Windows).
- Descriptor reads and POSIX waits retry on interruption. POSIX sleep
  resumes with the remaining interval. Windows rounds positive fractional
  milliseconds up. A successful child exit of 2 and a `ProcError` with
  payload 2 have distinct result tags.
- `mem::alloc` zero-initializes memory. Allocation failure still follows
  the assertion panic path. These APIs do not turn it into a file or
  process error. Output APIs still have no recoverable error result.

`tests/hosted_io.sh` runs debug and release programs against real files,
stdin, a separate child and the environment. It also injects host failures
into generated C to check error payloads, stream closure and buffer cleanup.
The optional sanitizer sweep exercises these same paths. This coverage
does not qualify native code generation or add freestanding services.

## Remaining library logic and runtime boundaries

The [math and splitting contracts](stdlib.md#math-and-borrowed-string-slices)
apply to the C99 backend. ENT-46 keeps the following responsibilities in Zov.

- **Floating point.** On the supported binary64 targets, values with
  magnitude at least 2^52 have no fractional bits. Zov checks this range,
  zero and nonfinite inputs before converting a value to `i64`. Nearest
  rounding compares the fractional remainder with one half. Square root
  stops scaling a positive infinity. The four transcendental functions
  still delegate to libm for range reduction and platform math behavior.
- **Integer bounds.** The Zov wrapper computes an inclusive width in
  `i64` and `u64`. It combines digits in base `RAND_MAX + 1` until the
  range covers the interval and discards the incomplete final bucket.
  This removes the extra bias from a simple remainder operation. The
  underlying generator and its state belong to the host. With a 32-bit
  C `int`, the range before a multiply is below 2^32 and the base is at
  most 2^31, so every product fits in `u64`.
- **Borrowed strings.** The shared splitter scans once and pushes each
  slice directly. Pointer reads require an index below the source length.
  A trailing CR is inspected only for a nonempty line. The returned
  vector owns the slice descriptors and borrows the original bytes.

The compiler still implements the representation and destruction of
`String`, C interop, program startup, panic handling and specialized output.
The private allocator and host adapters remain ABI boundaries. None of
these helpers changes the runtime hook signatures. C99 and native backends
share the qualified scalar subset. Native support for the full floating-point,
slice and aggregate paths still needs separate qualification.

`tests/math_contract.c` checks generated functions against C99 references
and explicit rounding results. The expected values for `round` cover signed
zeros, ties and both neighbors of ±0.5 independently of host library behavior.
The fixture checks NaN and infinity, and injects 15-bit and 31-bit random
sources to test both endpoints of the full `i32` range and rejection of an
incomplete bucket.
`tests/69_std_remaining_contract.zov` checks borrowed slices and arithmetic
boundaries. The freestanding tests inspect C headers and object references.

## Proposed boundary

Keep public modules written in Zov and keep OS-specific calls behind a
small, private runtime interface. The standard library should depend on
capabilities, not POSIX function names or Windows handles.

- **Core Zov layer:** strings/slices, checked arithmetic, pure string and
  math helpers. No OS interface and no implicit libc dependency.
- **Allocator capability:** allocate, resize, and release byte regions with
  a documented alignment, zero-size, failure, and ownership contract.
  Hosted default can initially adapt to the C allocator; freestanding
  implementations can supply hooks. Containers and owned String growth
  should share one contract rather than hard-code separate `calloc` and
  `realloc` paths.
- **Hosted services:** console streams, filesystem, environment/arguments,
  process spawn/wait, and clocks. Expose stable Zov types and errors;
  convert byte strings, path encodings, handles, and OS status values only
  in the adapter. Process launch remains argv-based and shell-free.
- **Freestanding services:** opt-in platform implementations for selected
  capabilities, passed through the existing runtime ABI or a versioned
  extension. An unavailable capability should keep producing a compile
  time diagnostic instead of a missing-symbol failure.
- **C FFI:** retain `use <header.h>` for deliberate user interop. Standard
  modules should not expose C structs, `FILE *`, `DIR *`, `errno`, or OS
  handles in their public signatures. Keep the C shim private and narrow;
  it can remain as an adapter after the algorithms move to Zov.

Do not make “native backend” mean “direct syscalls.” Native code generation
and OS services are separate decisions. The C99 backend remains supported,
and both backends must consume the same standard-library behavior contract.

## Migration sequence and gates

1. **Freeze contracts.** Add focused tests for each API's ownership,
   error, and boundary behavior. Resolve the gaps above before changing
   observable behavior. Record C99 as the reference implementation.
2. **Use the native/std qualification at the right scope.** ENT-41's
   representative `std::math::min` differential case passed through C99,
   native O0, and native O1, clearing the initial gate for this migration
   plan and pure-leaf work. That single case does not qualify every std
   module or construct; add C99/native differential coverage for each
   behavior before porting it.
3. **Specify runtime capabilities.** Settle allocator behavior and the
   private hosted/freestanding service ABI, including versioning, string
   encoding, error mapping, and which services exist per target.
4. **Port pure leaf code.** Move pure string helpers and pure math helpers
   first, then compare results through C99 and native backends. They should
   require no hosted adapter.
5. **Port allocation and containers.** Implement owned String support and
   the allocator interface, then `mem`, `vec`, `map`, `arena`, and
   `strsplit`. Keep the current ownership/borrow checks and destruction
   behavior; test allocator failure and overflow policy.
6. **Port hosted services by capability.** ENT-45 implements the C99
   behavior above for `io`, `fs`, `env`, `time`, and `proc`. Keep the
   host-specific adapters and run the same behavior tests on each target
   before claiming equivalent support in additional backends.
7. **Keep freestanding opt-in.** Add a runtime implementation only when a
   target explicitly supports that capability. Preserve `E0306` or a more
   precise capability diagnostic for unavailable services.
8. **Remove obsolete paths last.** Delete or narrow C helper code only
   after all supported backends, package builds, tests, and runtime examples
   use the new boundary. Retain direct C FFI as an explicit escape hatch.

## Existing evidence and scope

Relevant regression coverage includes `tests/09_std_vec_and_methods.zov`,
`tests/10_std_fs.zov`, `tests/13_std_arena_and_str.zov`,
`tests/14_bitwise_and_map.zov`, `tests/17_std_io.zov`,
`tests/18_std_time.zov`, `tests/19_std_math_and_separators.zov`,
`tests/20_string_ownership.zov`, `tests/21_long_stdin.zov`,
`tests/46_resource_destruction.zov`, `tests/55_map_string_keys.zov`,
`tests/56_zovsh_proc_fs.zov`, and the negative ownership cases under
`tests/neg/`. These tests are useful starting points, not complete platform
or failure-path coverage.

In scope: `lib/std`, generated support for those modules, the freestanding
runtime contract, and the boundary to host adapters. Out of scope: rewriting
the compiler implementation, replacing user C FFI, choosing a new public
API, or claiming native-backend qualification from this inventory.

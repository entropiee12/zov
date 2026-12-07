# Standard library C dependency inventory and migration design

Tracking: ENT-43 — Inventory std C dependencies and design full-Zov migration.

This is a source inventory of the standard-library and generated-support
surfaces at the current repository tree. It describes current dependencies;
it does not claim that all target combinations have equivalent behavior. The
proposed sequence is planning only. A wholesale standard-library rewrite stays
gated on native backend qualification and explicit API/ownership decisions.

## Current layers

There are four distinct C/platform surfaces. Keeping them separate avoids
mistaking “the standard library is written in Zov” for “programs need no C
runtime.”

1. **Zov library modules** in `lib/std/*.zov` contain most algorithms and
   expose the user-facing APIs.
2. **Private C imports** in those modules bind to ISO C library calls or
   `lib/std/zov_compat.h`. The C import preprocessor resolves these headers
   with the selected host C compiler. Import aliases stay module-private.
3. **Compiler-generated hosted support** in `src/codegen.c` implements
   `String`, ordinary `io::print`/`println`, `env` startup access, and panic
   reporting. These paths bypass some module bodies and directly emit C
   library calls.
4. **Compiler and package manager implementation** in `src/*.c` and
   `tools/pkg/main.zov` has separate hosted dependencies. Those are build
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
| `std::math` | Integer helpers, `sqrt`, random and floating-point helpers | `<math.h>` (`fmin`, `fmax`, `fabs`, `pow`, rounding and trig); `<stdlib.h>` (`rand`). Pure integer helpers and Newton `sqrt` are Zov. | Pure helpers are available freestanding; random/libm-backed functions are rejected. |
| `std::mem` | `drop`, typed `alloc`, `reallocbuf`, `freeptr` | Private `zov_alloc.h` adapter for allocation and release. Hosted implementation uses the C allocator; freestanding targets provide runtime hooks. Allocation failure uses the language assertion panic. | Hosted by default; freestanding allocation requires platform hooks. Hosted hooks are injectable in tests. |
| `std::vec` | Generic growable vector, slices, insertion/removal and destruction | Depends on `std::mem`; owns a resizable buffer and destroys owned elements. Bounds failures use the language assertion panic. Algorithms are in Zov. | Hosted only through allocator dependency. |
| `std::map` | Generic open-addressed map, owned String keys, borrowed `str` lookups | Depends on `std::mem`; hashing, probing and table logic are Zov/compiler-generated. Invalid required lookups and invariant failures use the language assertion panic. | Hosted only through allocator dependency. |
| `std::arena` | Bump allocator, reset and free | Backing storage uses `std::mem`; bump allocation and alignment logic are Zov. | Hosted only through allocator dependency. Reset does not destroy values placed in the arena. |
| `std::io` | `readline`, `print`, `println`, `flush` | `<stdio.h>` for streaming and output; `zov_compat.h` for descriptor read. `codegen.c` specializes ordinary print calls into generated `stdio` code. | Hosted only today; input/output need a platform capability in a freestanding port. |
| `std::fs` | Whole-file read/write, existence/type checks, create/remove/rename | `<stdio.h>`, `<dirent.h>`, and `zov_compat.h`; uses file streams, access, directory open, unlink, mkdir/rmdir and rename wrappers. | Hosted only. The compatibility header maps some operations to POSIX or Windows CRT APIs. |
| `std::env` | Arguments, environment lookup/mutation, cwd and chdir | `<stdlib.h>` and `zov_compat.h`; `argscount`/`argat`/`get` also use compiler-generated startup/environment helpers. | Hosted only. `get` borrows environment storage; `getstr` copies it. |
| `std::time` | Sleep by seconds or milliseconds | `zov_compat.h`: `nanosleep` on POSIX and `Sleep` on Windows. | Hosted only. Current public surface is sleep, not a clock API. |
| `std::proc` | Run a program with an argument slice and wait for exit | `zov_compat.h`: `posix_spawnp` + `waitpid` on POSIX, `_spawnvp` on Windows; Windows shim quotes CRT command-line arguments. | Hosted only. It does not invoke a shell. |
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

`src/platform.c` and `include/platform.h` are a separate adapter for the
compiler executable itself (executable path, process environment, path
operations, and running generated programs). They should not be confused
with `zov_compat.h` or included wholesale in the standard-library rewrite.

## Current public API and semantic gaps to preserve or decide

The public API is small and its error detail is uneven. Existing behavior
must be captured before implementation changes:

- `fs::readstr` returns error tag `1` when open fails and `2` when size
  lookup fails. It currently ignores seek failures and does not verify a
  short `fread`; `writestr` does not check short writes or close failure.
  `exists`, `isfile`, and `isdir` collapse errors into booleans.
- `env::get` returns a borrowed view into host environment storage;
  mutation may invalidate it. `getstr` copies it into owned storage.
  Environment-name conversion currently truncates names longer than 4095
  bytes in the generated helper; the intended policy for such names is
  unresolved.
- `proc::run` passes an argument vector without a shell. A normal child
  exit is returned directly; the POSIX shim maps a signal exit to `128 +
  signal`. Creation/wait errors currently collapse to the `ProcError`
  payload `2` in the Zov wrapper.
- `time` exposes relative sleeps only. Resolution, interruption, overflow,
  and whether sleep is allowed in a freestanding target need a contract.
- `mem::alloc` zero-initializes and panics on allocation failure;
  `reallocbuf` preserves contents and follows the same failure path. The global
  hosted allocator cannot currently be selected or scoped.
- `io::readline` reads one byte at a time, strips LF and one trailing CR,
  distinguishes empty lines from EOF, and returns numeric error payloads.
  Output formatting and output failure behavior are split between module
  code and compiler-generated code.
- `str`/`String` use byte slices, while filesystem paths and process/env
  inputs are converted to NUL-terminated C strings. Embedded NUL handling,
  path encoding, and invalid UTF-8 policy are not uniformly specified.

These observations are migration requirements or open design questions,
not authorization to change the current API in this issue.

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
6. **Port hosted services by capability.** Move `io`, `fs`, `env`, `time`,
   and `proc` in separate slices. Keep OS-specific details in adapters;
   qualify Linux, macOS, Windows, and FreeBSD behavior per function rather
   than inferring support from a successful compile.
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

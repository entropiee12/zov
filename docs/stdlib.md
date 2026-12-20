# Zov standard library environments

`zovc` compiles the same `.zov` sources for hosted programs and for
`--freestanding` kernels. This table records which modules are available
in each environment and what they depend on.

| Module | Hosted | Freestanding | Depends on |
|---|---|---|---|
| core language (`str` values, slices, `String::fromowned`) | yes | yes | nothing / platform buffer |
| `std::mem` | yes | no (`E0306`) | private `zov_alloc.h` capability; hosted C allocator adapter |
| `std::vec` | yes | no (`E0306`) | `std::mem` |
| `std::map` | yes | no (`E0306`) | `std::mem` |
| `std::arena` | yes | no (`E0306`) | `std::mem` |
| `std::io` | yes | no (`E0306`) | `stdio.h` and private `zov_compat.h` descriptor-read adapter |
| `std::fs` | yes | no (`E0306`) | `stdio.h` and private file and path adapters in `zov_compat.h` |
| `std::env` | yes | no (`E0306`) | compiler-generated argument and environment access plus `zov_compat.h` |
| `std::time` | yes | no (`E0306`) | `zov_compat.h` (`nanosleep` on POSIX, `Sleep` on Windows) |
| `std::proc` | yes | no (`E0306`) | `zov_compat.h` (`posix_spawnp`/`waitpid` on POSIX, `_spawnvp` on Windows) |
| `std::math` | yes | all except `randint`, `pow`, `sin`, `cos`, `tan` (`E0306`) | Zov helpers plus hosted `math.h` and `stdlib.h` primitives |
| `std::str` | yes | yes | nothing: zero-copy queries only |
| `std::strsplit` | yes | no (`E0306`) | `std::vec` for `splitbyte`/`lines` |

## Notes

- [Byte regions](ownership.md#byte-regions-and-raw-arenas) provide a
  fixed-capacity or heap-growing scratch buffer with recoverable allocation
  and borrowed slices. The raw `Arena` remains available for pointer users.

- Strict C99 portability and operating-system portability are different
  claims. Several hosted modules use operating-system APIs through the
  private `lib/std/zov_compat.h` adapter, which has POSIX and Windows
  branches. Hosted generated code also uses C library routines directly.
  The current dependency inventory and migration design are in
  [`stdlib-c-dependencies.md`](stdlib-c-dependencies.md).
- A freestanding build does not emit hosted headers for a module it
  rejects, nor for libm-backed `std::math` declarations that were skipped.
  The diagnostic is `E0306` at the first call site, for example
  `std::vec depends on std::mem and is unavailable in freestanding
  builds` or `std::math::pow uses the hosted C math library`.
- Standard-library names use vintage UNIX-style smooshed lowercase:
  `readline`, `splitbyte`, `startswith`, `getref`, `findref`, `freeptr`.
  No user-facing function in `lib/std` uses underscores.
- `std::str` is pure: `eq`, `startswith`, `endswith`, `findbyte`, and
  `trim` are zero-allocation sub-slice queries and work in kernels.
  Allocating `splitbyte` and `lines` live in `std::strsplit`, which is
  hosted-only because it returns `Vec[str]`.
- `std::math` supports integer operations, floating-point comparisons,
  clamping, absolute values, rounding and square root in freestanding
  builds. Only `randint`, `pow`, `sin`, `cos` and `tan` require a host.
  Calls to those functions report `E0306` in freestanding builds.
- A kernel can expose its own C functions with `use <header.h> as name;`
  and call them from Zov like any other C import. That is how a platform
  allocator or console is integrated today.
- `Map[K, V]` supports owned `String` keys: keys hash and compare by
  bytes, insertion/replacement/removal/clear/free destroy owned keys and
  values, and the fallible `findref`/assertion-panic `getref` lookups borrow the
  map for the lifetime of the returned reference.
- `Map[String, V]` adds zero-allocation `str` probes: `findstr`,
  `getstrref`, `containsstr`, `removestr`, and `takestr`. They hash and
  compare the borrowed bytes directly, so `$PATH`-style lookups never
  allocate a temporary `String`. `findstr` and `containsstr` are
  fallible/boolean; `getstrref` raises the standard assertion panic on a
  missing key like `getref`.
- Canonical intrinsic spellings are smooshed lowercase:
  `String::fromowned` and `hashval`. `String::from_owned` and `hash_val`
  remain accepted as compatibility aliases.
- C imports such as `use <stdio.h> as c;` inside `std::io` stay private
  to the module in both environments.
- Owned `String` buffers obtained from `String::fromowned` are released
  through `zov_rt_free`; see [runtime/README.md](../runtime/README.md).
- Packaging and dependencies are managed via `zov pkg`; see [the package guide](packages.md)
  for package manifests (`zov.toml`), remote fetching, and caching.

## Math and borrowed string slices

- `floor` and `ceil` round toward negative and positive infinity.
  `round` chooses the nearest integer with halfway cases going away from
  zero. All three preserve signed zero and pass through infinities and NaNs.
- `fmin` and `fmax` select the numeric argument if only one argument is NaN.
  Under default floating-point rounding, mixed zero signs give negative zero
  for the minimum and positive zero for the maximum. `fclamp` applies
  `fmax` with the lower bound, then `fmin` with the upper bound.
- `sqrt` uses a scaled Newton iteration. It retains the existing result of
  positive zero for nonpositive inputs. Positive infinity returns positive
  infinity, and NaN produces NaN.
- `abs` takes an `i32` and returns an `i32`. The magnitude of −2147483648
  cannot fit, so this input triggers the standard assertion panic (`E1006`).
  `nextpow2` returns zero when the next power exceeds the `u32` range.
- `randint(lo, hi)` includes both endpoints. It accepts the full ordered
  `i32` range and raises `E1006` if `lo > hi`. Zov maps the host's `rand`
  samples into the requested interval. The sample sequence depends on the
  host and may change between versions.
- `std::strsplit::splitbyte` and `lines` return an owned vector of views.
  Keep the source alive until the last use of a view and free the vector.
  Empty fields are retained, including the one after a final delimiter.
  `lines` splits on LF and drops one trailing CR from each field, including
  the final field. `splitbyte` leaves CR bytes intact.

## Hosted I/O and platform services

These contracts apply to hosted C99 programs. Freestanding programs can
import these modules without pulling in their host APIs. Calling a hosted
function reports `E0306` at the call site. Free each returned owned
`String` when finished with it.

- `std::io::readline` returns one owned line, including an empty string
  for a blank line. It drops the LF and one trailing CR. An unterminated
  final line is returned before `Eof`. A failed read discards any partial
  line and returns `IoError` with payload 1. Payload 2 indicates the line
  exceeded the buffer limit. `print`, `println`, and `flush` return `void`.
- `std::fs::readstr` reads a seekable file in binary mode into an owned
  string. `writestr` keeps the host's text-mode newline handling. File
  contents may contain zero bytes. Both operations report the first
  failure via `FsError` as shown below. A failed write can leave a partial
  file. `exists`, `isfile`, `isdir`, `mkdir`, `rename`, `remove`, and
  `rmdir` return false on failure. `isfile` tests for a regular file.
- `std::env::argscount` and `argat` expose program arguments. `get`
  borrows host environment storage, which can change after `set` or
  `unset`. Use `getstr` for an owned copy. Names must be 1 to 4095 bytes
  and contain neither `=` nor a zero byte. Values cannot contain zero
  bytes. Invalid lookup names produce `EnvNotFound`, and invalid edits
  return false. `cwd` returns an owned path or `EnvNotFound`. `chdir`
  returns a boolean.
- `std::proc::run(prog, args)` passes arguments directly to the program,
  waits, and returns its exit code (or `128 + signal` on POSIX). An empty
  program, a zero byte in the program or arguments, or a spawn or wait
  failure produces `ProcError` with payload 2. A child that exits with 2
  returns a successful `i32` result.
- `std::time::sleepms` accepts the full `u32` millisecond range.
  `sleep` truncates positive seconds to whole microseconds and ignores
  nonpositive, nonfinite, or out-of-range durations. Actual resolution
  depends on the host.

| `FsError` payload | First failure |
|---|---|
| 1 | Invalid path or failed open |
| 2 | Seek, size lookup, or unrepresentable buffer size |
| 3 | Short read, short write, or failed flush |
| 4 | Failed close |

Filesystem operations and `env::chdir` use exactly the bytes of a path
slice. For compatibility with existing callers, a path may include one
final zero byte. Any earlier zero rejects the path. The host determines
path encoding.

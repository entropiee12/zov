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
| `std::fs` | yes | no (`E0306`) | `stdio.h`, `dirent.h`, and private POSIX/Windows adapters in `zov_compat.h` |
| `std::env` | yes | no (`E0306`) | compiler-generated process/environment access plus `stdlib.h` and `zov_compat.h` |
| `std::time` | yes | no (`E0306`) | `zov_compat.h` (`nanosleep` on POSIX, `Sleep` on Windows) |
| `std::proc` | yes | no (`E0306`) | `zov_compat.h` (`posix_spawnp`/`waitpid` on POSIX, `_spawnvp` on Windows) |
| `std::math` | yes | partly: pure helpers yes, libm functions no (`E0306`) | pure Zov; `math.h`/`stdlib.h` only for hosted functions |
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
- `std::math` keeps the established single-module API but gates each
  function. Pure helpers (`min`, `max`, `clamp`, `abs`, `sqrt`, `popcnt`,
  `nextpow2`) are checked and emitted in freestanding builds; `sqrt` uses
  a portable Newton iteration rather than libm. `randint` and the libm
  functions (`pow`, trig, rounding, `fmin`/`fmax`) report `E0306` at the
  call site, and their C headers are not emitted.
- A kernel can expose its own C functions with `use <header.h> as name;`
  and call them from Zov like any other C import. That is how a platform
  allocator or console is integrated today.
- `std::env` exposes `argscount`, `argat`, zero-copy `get`, owned
  `getstr`, `set`, `unset`, owned `cwd`, and `chdir`. `cwd` grows its
  buffer and returns `EnvNotFound` on failure. `std::fs` exposes
  `readstr` (owned `String`), `writestr`, `exists`, `isfile`, `isdir`,
  `mkdir`, `rename`, `remove`, and `rmdir`; every path is copied to a
  temporary NUL-terminated buffer and released before return.
- `std::proc::run(prog, args)` starts the program with a temporary
  NUL-terminated argv, waits for it, frees every temporary buffer, and
  returns the exit code (`128 + signal` when a POSIX child was signaled,
  or `ProcError` on creation/wait failure). It uses `posix_spawnp` and
  `waitpid` on POSIX and `_spawnvp` on Windows; it is hosted-only and
  reports `E0306` in freestanding builds.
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
- Module-private C imports (`use <unistd.h> as u;` inside `std::io`) are
  not visible to importers in hosted or freestanding builds.
- Owned `String` buffers obtained from `String::fromowned` are released
  through `zov_rt_free`; see [runtime/README.md](../runtime/README.md).
- Packaging and dependencies are managed via `zov pkg`; see [the package guide](packages.md)
  for package manifests (`zov.toml`), remote fetching, and caching.

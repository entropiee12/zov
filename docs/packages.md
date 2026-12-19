# Zov package commands

`zov pkg` manages dependencies, cache, lockfiles, and toolchains. These commands are part of the same `zov` binary as the compiler. Use either `zov pkg` or `zovc pkg`. The root-level C99 `pkg/` component is the sole package-manager implementation and is linked into the existing compiler executable.

## Native package adapter development dependencies

The native C package manager uses libgit2 for Git operations and libcurl for
HTTP(S) downloads. Build and test it with `pkg-config` (or `pkgconf`) and
development headers for both libraries:

```sh
make test-pkg-native
```

The downloader verifies TLS certificates and hostnames, limits redirects to
HTTP and HTTPS, and verifies SHA-256 before publishing an archive in the cache.
`file://` is enabled only in the local test fixture build. The Git adapter
resolves revisions to full commit IDs and permits offline checkout only for an
already cached pinned commit. The default and release builds use the native
manager. Install libgit2 and
libcurl development packages plus `pkg-config` (or `pkgconf`) to build from
source. Release archives bundle the required non-system shared-library closure
and notices; installed releases do not require the development packages.

The supported adapter baseline is libgit2 1.1.0+ and libcurl 7.81.0+. Builds enforce these minimum versions through `pkg-config`. The Ubuntu 22.04 CI job reports and tests that distribution's dependency versions; the cross-platform jobs use each host's newer packages. Local HTTPS fixtures exercise a TLS handshake with an explicitly trusted test certificate, while the native CLI integration downloads a pinned public archive over HTTPS using each runner's default trust configuration. Git fetching honors the `GIT_SSL_CAINFO`/`GIT_SSL_CAPATH` or `SSL_CERT_FILE`/`SSL_CERT_DIR` overrides when set. On macOS it falls back to `/etc/ssl/cert.pem` when no override is set, which covers Homebrew OpenSSL builds whose configured CA path is absent. Windows uses the `libgit2-winhttp` backend and the Windows trust store. Linux and BSD trust behavior follows the selected library backend and host CA configuration. libgit2 is GPL-2.0 with a linking exception. libcurl uses its curl license (an MIT/X11-style license). Their transitive TLS and compression dependencies retain their own licenses and notices; the release bundle includes notices for every distributed library.

The Windows CI build uses the MSYS2 `libgit2-winhttp` and `curl-winssl`
packages so native Git and HTTP requests use Windows' TLS trust services.
The default MSYS2 OpenSSL build does not use the Windows certificate store.

## Release runtime library assessment

The native build uses `pkg-config --libs` to select the build host's libgit2
and libcurl. Development builds use the host's libraries. Install and release
archives bundle the shared libraries they need, with platform loader paths and
upstream notices.

| Strategy | Distribution and runtime cost |
| --- | --- |
| System shared libraries | Smallest packaging change. Users must install compatible libgit2 and libcurl runtime packages; the TLS backend follows those packages' configuration, while certificate trust follows their CA source and the host's trust setup. CI already installs system packages on Linux, macOS, Windows, and FreeBSD. |
| Bundled shared libraries (selected) | Keeps a release self-contained. Packaging collects each platform's runtime dependency closure, sets loader paths or install names (and DLL handling on Windows), and ships upstream notices. TLS trust continues to use each platform library's configured backend and certificate store. |
| Static linking | Avoids shared-library prerequisites, but requires platform-specific static dependency builds and link flags for each TLS, compression, and other transitive library. It does not remove license-notice work. |

To build a package or install it directly on the build host:

```sh
make dist DISTDIR=dist-native
make install PREFIX="$PWD/install-native"
sh tools/check-native-package-install.sh "$PWD/install-native"
```

The packaging step copies the non-system shared-library closure and its
notices. Linux and FreeBSD packaging use `ldd`, `realpath`, and `patchelf`.
The executables use a relative loader path to `bin/.zov-native`, and every
bundled library can load its dependencies from that directory. macOS
packaging uses Python 3 and Apple developer tools to rewrite install
names and apply ad hoc signatures to the staged copies. Windows packaging
uses `MINGW_PREFIX` and the toolchain's `objdump` (or `OBJDUMP` when set).
The DLLs are placed beside both executables.

The notices are installed under `share/licenses/zov/native-pkg` with one
directory named for each copied library. Packaging looks for notices in the
host package's files. If those files are missing or incomplete, populate
`ZOV_NATIVE_NOTICE_DIR/<library-filename>/` with the matching upstream
`LICENSE`, `COPYING`, `COPYRIGHT`, or `NOTICE` files. Supply complete notices
for the exact library versions used in the package. Packaging fails when it
cannot locate a notice for a copied library.

Verify a distribution archive in a fresh prefix on a compatible OS
without the development libraries. On Linux, macOS, and FreeBSD use
`./install.sh --from-dir "$PWD/dist-native" --prefix "$PWD/check-native"`.
On Windows run `.\install.ps1 -FromDir .\dist-native -Prefix .\check-native`
from a fresh PowerShell session. Then run
`sh tools/check-native-package-install.sh "$PWD/check-native"` from the
matching build-tool shell. The check verifies the installed binaries and
bundled notices in a cleared environment. On Linux or FreeBSD, also run
`sh tests/test-native-elf-relocation.sh` to verify a relocated executable
can load both direct and transitive dependencies after the original library
directories have moved.

Bundling does not change the selected TLS backend. The host still supplies
OS libraries, its certificate trust configuration, and the compiler backend
requirements. PR checks run the pinned HTTPS package fetch on Linux, macOS,
and Windows; FreeBSD validation runs in scheduled or manually dispatched CI.

Build the native CLI with `make`. The command implementation is compiled from
the root-level C99 `pkg/` component and linked directly into `zov` and `zovc`.
`zov pkg fetch` and `zov pkg lock` handle path, Git, and URL graphs. URL
dependency tables accept `url` and `sha256`, Git tables accept `git` and
optional `rev` or `tag`, and path tables accept `path`. Unknown fields are
rejected to catch misspelled source settings. URL
archives are SHA-256 verified before they are unpacked. The native extractor
supports gzip-compressed tar archives, USTAR, GNU long names, PAX path/size
records, and safe internal symbolic and hard links; traversal, escaping links,
and special files are rejected. Extraction uses a private staging directory,
then publishes into the digest-keyed cache. Offline fetch re-extracts from the
verified cached archive, repairing modified extracted files.

Git pins
are reused while the locked source URL and requested revision match the
manifest. To resolve a moved branch intentionally, remove its pin from
`zov.lock` before fetching online. Pass `--offline` to require both a
matching lock pin and cached source. The native adapters share
`$ZOV_HOME/cache`: Git checkouts live under `cache/git`, verified URL archives
under `cache/dl/<sha256>`, and extracted URL packages under `cache/tar/<sha256>`.
Without `ZOV_HOME`, the cache defaults to `$HOME/.zov/cache`. Windows uses
`TEMP` when `HOME` is unavailable. On POSIX, the fallback without `HOME` is
`/tmp/.zov/cache`.

Set `ZOVC` to select the compiler used by package commands. Without it, the
native manager uses the current `zov` executable when available. Git TLS trust
overrides are described in the native adapter section above.

The native package CLI routes `init`, `add`, `fetch`, `lock`, `tree`, `check`,
`build`, `run`, `install`, `version`, and `toolchain` commands through C99
modules. Ordinary `zov check` and `zov build` continue to consume only local
dependencies; use `zov pkg fetch` first when compiling a remote dependency
locally. Release archives use the same native package commands and bundle the
required runtime libraries. Release CI validates Linux, macOS, and Windows;
the FreeBSD native package job has passed in a manually dispatched CI run.

Compiler commands such as `zov check` and `zov build` work with local dependencies offline. For remote dependencies, use `zov pkg fetch` before compiling locally, or `zov pkg build` to resolve and build. The package manager passes cached dependencies to the offline compiler. Package commands can use the network; `zov pkg build --offline` requires cached dependencies.

Compiler package imports currently use one flat alias-to-directory mapping. If
different dependency branches resolve the same alias to different package
directories, `zov pkg check`, `build`, and `run` report a conflict before
invoking the compiler instead of selecting one directory silently. Use unique
dependency aliases across the resolved graph or make the dependencies resolve
to the same directory.

Use `zov.lock` for dependency locks and `ZOV_HOME` to override the package cache. The `zovc` manifest field specifies the minimum compiler version.


## `zov.toml` Manifest Specification

Every Zov package is configured by a `zov.toml` manifest located in the project root:

```toml
[package]
name = "my_service"
version = "0.1.0"
edition = "2026"
entry = "src/main.zov"

[dependencies]
# Local path dependency (supported directly by offline zovc)
local_util = { path = "../local_util" }

# Remote Git dependency (fetched and pinned by zov pkg)
web_router = { git = "https://github.com/example/web_router.git", rev = "v1.2.0" }

# Remote URL tarball with cryptographic checksum (fetched and verified by zov pkg)
json_codec = { url = "https://example.com/releases/json_codec-0.4.0.tar.gz", sha256 = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" }
```

### Fields

- `package.name`: Unique identifier for the package.
- `package.version`: Semver version string (e.g. `"0.1.0"`).
- `package.edition`: Language edition year (e.g. `"2026"`). Rejection occurs if unsupported (`error[E0903]`).
- `package.zovc`: Minimum required compiler version. If `zovc` is older, build aborts with an actionable error. `zov init` fills this from the version in the canonical C header.
- `package.entry`: Optional path to the entry point (defaults to `src/main.zov`).
- `package.freestanding`: Optional boolean for a freestanding build.
- `c-libraries.links` and `c-libraries.include_dirs`: Optional string arrays of C libraries and include directories.
- `dependencies.<name>`:
  - `path = "..."`: Local filesystem path relative to the manifest directory.
  - `git = "..."`: Remote or local Git repository URL.
  - `rev = "..."` or `tag = "..."`: Git branch, tag, or commit hash.
  - `url = "..."`: HTTP/HTTPS tarball URL (`.tar.gz` or `.tgz`).
  - `sha256 = "..."`: Cryptographic SHA-256 hash required for URL tarball verification.

`rev` and `tag` are Git-only fields, and `sha256` is URL-only. Conflicting known source fields are rejected.

---

## `zov.lock` Lockfile

Running `zov pkg fetch` or `zov pkg build` generates or updates `zov.lock` in the project root. The C lockfile API writes canonical version 1 records.

Ordinary compiler project commands read the project lock and use cached remote
dependencies offline. They do not update the lock or access the network.
Verified URL archives may be extracted again into the package cache. Explicit
`--pkg name=path` mappings take precedence throughout the graph and need no
lock pin. If a remote dependency has no matching pin or cached source, run
`zov pkg fetch` in the project directory or provide a local mapping.

The native package manager recognizes two unversioned legacy layouts for
diagnostics: repeated `[[package]]` records and the older `[lock]` records.
It does not reuse their pins or rewrite them automatically. Before migrating
one, set every Git dependency's `rev` in `zov.toml` to its intended immutable
commit, confirm every URL dependency has its intended SHA-256 digest in the
manifest, and review path dependencies because legacy cached paths are not
project-relative paths. Then move the old `zov.lock` out of the project and
run `zov pkg fetch` to create a version 1 lockfile. If a legacy lock with
package records remains, native `fetch`, `lock`, `tree`, `check`, `build`, and
`run` stop with a migration diagnostic and leave that file unchanged. Legacy
checksums are not treated as SHA-256 integrity data.

Example `zov.lock`:

```toml
# This file is automatically generated by zov pkg.
# Do not edit manually.
lock_version = 1

[[package]]
id = "root/web_router"
parent_id = "root"
name = "web_router"
version = "1.2.0"
source = "git"
git = "https://github.com/example/web_router.git"
rev = "v1.2.0"
commit = "d6a8f192b67823e1c6a281e05d048d0cf4893812"

[[package]]
id = "root/json_codec"
parent_id = "root"
name = "json_codec"
version = "0.4.0"
source = "url"
url = "https://example.com/releases/json_codec-0.4.0.tar.gz"
sha256 = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
```

Each `id` is unique in the lockfile. `parent_id` is `root` for a direct dependency or the declaring package's `id` for a transitive dependency. Path sources store a path relative to the declaring package's manifest. Git sources store both the requested `rev` when present and the resolved immutable `commit`. URL sources require a SHA-256 digest. Version strings are informational and do not identify a source. Legacy FNV checksums are not cryptographic integrity checks.

URL fetches use the full URL from `zov.toml`. The lockfile stores the URL's
scheme, host, and path with userinfo, query parameters, and fragments removed;
the SHA-256 digest pins the exact archive bytes.

---

## Cache Layout (`$ZOV_HOME`)

By default, `zov pkg` stores cached dependencies, downloaded archives, and installed toolchains under `~/.zov`. This can be customized by setting the `ZOV_HOME` environment variable.

Directory hierarchy:

```
$ZOV_HOME/
├── cache/
│   ├── git/
│   │   └── <source-hash>/
│   │       └── <commit>/      # Checkout at the pinned commit
│   ├── dl/
│   │   └── <sha256>           # Verified archive bytes
│   └── tar/
│       └── <sha256>/          # Unpacked archive contents
└── toolchains/
    └── <version>/             # Installed Zov toolchains
```

---

## Package commands

### `zov pkg init [dir]`
Initializes a new Zov package. If `dir` is omitted, initializes the current working directory. Uses the same initializer as `zov init` and preserves existing regular files. If `ZOVC` names an available compiler, `zov pkg init` runs that compiler’s `init` command and returns its exit status. Empty or missing compiler paths use the built-in initializer.

### `zov pkg fetch`
Reads `zov.toml`, downloads remote dependencies (Git and URL), verifies SHA-256 integrity, resolves transitive dependencies, caches them in `$ZOV_HOME`, and generates `zov.lock`.

### `zov pkg add <name> [options]`
Appends a dependency to `zov.toml`:
- `--git <url> [--rev <rev>]`
- `--url <url> --sha256 <hash>`
- `--path <dir>`

### `zovc pkg install PATH [--prefix DIR]`

Build an executable from a local package directory and install it under
`DIR/bin` (default `~/.local/bin`). Use a checked-out revision you intend to
install. For example, with the tool repositories as siblings:

```sh
zovc pkg install ../zovfmt
zovc pkg install ../zovlint
```

Installation uses the offline compiler. Fetch remote project dependencies
with `zov pkg fetch` before installing if the project requires them. Add the
destination directory to `PATH` to use the installed commands.

### `zov pkg check`
Fetches dependencies if needed, then invokes `zov check` with `--pkg <name>=<cached_path>` flags and `--edition`.

### `zov pkg build [--release] [--offline]`
Fetches dependencies (unless `--offline` is specified), then invokes `zov build` with `--pkg` mappings to build the executable into `target/`.

### `zov pkg run [--release] [--offline] [-- <run-args>...]`
Builds the project and executes the binary, forwarding arguments and standard input. Arguments after `--` are passed literally, including empty arguments and flags such as `--release`.

### `zov pkg tree`
Visualizes the resolved dependency hierarchy in ASCII format:

```text
my_service v0.1.0
├── local_util (path: ../local_util)
├── web_router (git: https://github.com/example/web_router.git @ d6a8f19)
└── json_codec (url: https://example.com/releases/json_codec-0.4.0.tar.gz)
```

### `zov pkg lock`
Refreshes and verifies the validity of `zov.lock` against `zov.toml`.

### `zov pkg toolchain [status|list|install <release-tag|latest|URL>]`
- `status`: Displays active `zovc` compiler version and project minimum requirement.
- `list`: Lists installed toolchain versions under `$ZOV_HOME/toolchains`.
- `install <release-tag|latest|URL>`: Downloads the matching host release archive,
  verifies it against that release's `SHA256SUMS`, safely extracts it under
  `$ZOV_HOME/toolchains/<tag>`, and leaves an existing installation untouched.
  A numeric version such as `1.2.3` selects tag `v1.2.3`; an explicit tag or
  `latest` may also be supplied. A URL must point to the matching asset on the
  official `github.com/entropiee12/zov` release path; arbitrary hosts and asset
  names are rejected. This command installs files but does not change the
  active compiler. The release workflow builds assets for Linux x86-64/ARM64,
  macOS x86-64/ARM64, Windows x86-64, and FreeBSD x86-64.

### `zov pkg version`
Displays the active Zov compiler version.


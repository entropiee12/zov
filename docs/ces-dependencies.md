# CES dependency inventory

Audited against `893317056d587b5e58f769302adc3938e38477ca` on 2026-12-06, after the POSIX
make/sh migration and centralized product version change. This records current dependencies and pinning policy; it is
not an endorsement of every CI host's rolling package versions. Changes follow
[CES-007](../CES.md#protected-baseline). The compiler is intended to build
without Python or network access once its source and selected backend inputs
are present.

| Scope | Current pin or version policy; license | Purpose, platform impact and exit |
| --- | --- | --- |
| First-party compiler/bootstrap | In-tree C99, GPL-3.0-only; `CC` is configurable. CI uses the runner's GCC on Linux, Apple Clang on macOS, and MinGW-w64 GCC on Windows. Exact compiler versions follow the hosted runner image and are not pinned. | Builds the C-only bootstrap, unified compiler/package manager, and generated compiler C. Keep ISO C99 diagnostics and system-driver checks. GCC or Clang plus the target SDK are alternatives by host; no compiler framework is required. |
| Generated programs and std/runtime | In-tree generated C, runtime and standard library; BSD-2-Clause. Target libc, libm, and platform APIs are supplied by the OS/SDK. POSIX-host code targets POSIX.1-2017; Windows uses guarded CRT/Win32 adapters. | Provides standard hosted operations and ABI support. See [stdlib C dependencies](stdlib-c-dependencies.md). Keep C99 output and platform adapters; reduce host dependencies only with behavior and target tests. |
| Optional embedded compiler | TinyCC submodule at gitlink `e23dabed154a8495f3ac1ff3cc9d04fa1c207893`; upstream per-file notices and COPYING/RELICENSING govern. Linux and BSD select it by default; macOS and Windows use system-driver profiles. | Supplies libtcc, libtcc1 and headers for the embedded backend. Upstream build rules require GNU make, a C compiler and shell; first-party make calls it in an isolated vendor step. Linux links pthread and dl; other hosts use their platform libraries. `USE_LIBTCC=0` is the removal/fallback path. Review upstream changes and preserve all vendor notices. |
| First-party build and install | POSIX.1-2017 make and sh for first-party rules. GNU Make and BSD make are supported. Python is not needed for ordinary builds. Windows release/install retains PowerShell and MSYS2. | Source archives and packaging use Git, tar/gzip, install, mkdir, cp, ln, rm, sed and other host utilities. Review each utility against the selected platform; GNU make is only an upstream TinyCC exception. Git is used for submodules, source archives and Git package dependencies. |
| Package manager remote dependencies | Compiler bootstrap and ordinary builds have no required Zov package dependency. CI/developer formatting declares zovfmt in `tools/pr-ready/zov.toml` at Git commit `d73670e3b36ad8e89f1bbd06ab936b40f7bd942e`; `tools/check-zov-format.py` resolves it through `zov pkg fetch` in a temporary project and writes a temporary lockfile. The package manager itself is in-tree C99 bootstrap/generated C and Zov source, GPL-3.0-only. | The pinned formatter is a quality-tool dependency only; it is not part of compiler bootstrap or ordinary builds. Git is required for package fetching, while local path and cached/offline compiler use remain available. Keep lockfile pinning, input validation and offline behavior. |
| Opt-in native package distribution | Host versions of libgit2, libcurl, and their linked non-OS dependency closure. Notice and version information follow host package metadata and upstream files. The host also supplies patchelf for Linux and FreeBSD packaging (Debian 12 tested 0.14.3-1+b1, GPL-3.0-or-later with an LGPL-2.1-or-later ELF header), Python 3 and Apple developer tools for macOS, and MinGW objdump for Windows. | The package maintainers own bundling and review the upstream notice set. Patchelf is a packaging-time ELF editor. Static linking or host runtime dependencies would remove the ELF editor but change the distribution strategy. Use the default embedded-manager profile to remove the opt-in packaging dependencies. See [Zov package commands](packages.md#release-runtime-library-assessment). |
| Compiler quality tools | Uncrustify, Cppcheck and ShellCheck are installed from the Ubuntu runner's package repository (versions roll with the image). zovfmt is fetched at the exact Git commit in `tools/pr-ready/zov.toml` (`d73670e3b36ad8e89f1bbd06ab936b40f7bd942e`). Python checker/report scripts use the standard library (PSF license). | Developer/CI-only; none is part of compiler build or runtime. Review tool and rule changes, retain fixture coverage, and keep report-only checks distinct from required build gates until their baseline is reviewed. |
| Test, release and platform tools | C/POSIX system tools, Git, Bash where the test harness requests it, sanitizers, target SDK/linker inspection tools and Python 3 stdlib. Windows tests use MSYS2 packages; FreeBSD validation runs in a FreeBSD VM and explicitly supplies GNU make for TinyCC. These host packages are not version-pinned. | Used only for validation and release packaging. Record actual runner/job results; do not infer portability from tool names or static checks. Use system C compilers and focused platform jobs as alternatives where possible. |
| Hosted CI actions | Workflow references are mutable major tags: checkout `@v4`, upload/download-artifact `@v4`, github-script `@v7`, setup-msys2 `@v2`, freebsd-vm `@v1`, and softprops/action-gh-release `@v2`. Upstream package metadata at those refs on 2026-12-06 reports checkout 4.3.0, upload-artifact 4.6.2, download-artifact 4.3.0, github-script 7.0.1, action-gh-release 2.6.2, and freebsd-vm 1.5.9; these are snapshots, not versions pinned by this workflow. MIT is declared in the upstream package metadata or license file for checkout, both artifact actions, github-script, action-gh-release, and freebsd-vm. setup-msys2's current default branch declares MIT, but the `v2` ref did not expose a license file or release version in the inspected metadata, so its exact-ref license and version remain unverified. | CI-only; no compiler/bootstrap dependency. Actions maintain their own bundled and transitive dependencies. The upstream github-script lockfile and setup-msys2 CycloneDX file were located, but their complete transitive license inventories have not been audited here. Recheck action refs, release metadata, notices/SBOMs, permissions and security status when updating. Consider immutable SHA pinning only as a separately reviewed supply-chain change. |
| External ecosystem adapters | Astro/Starlight documentation, editor integrations and related language/platform SDKs are versioned in their own repositories. | They do not participate in compiler bootstrap, C99 code generation or generated-program runtime. Maintain and license them under each repository's own dependency policy. |
| Deferred C++ and GPU research | No C++ implementation, GPU SDK, GPU runtime or GPU compiler is selected or required. | Any future experiment needs an approved CES RFC and a separate inventory of toolchain/runtime versions, licenses, target reach, maintenance/security ownership and removal path. The C-only CPU build remains available. |

## Observed hosted package snapshots (2026-12-06)

These versions were reported by hosted CI package managers on the listed runs.
The workflow installs from rolling repositories and does not pin these
versions; this is evidence for those runs, not a reproducible dependency lock.
Package and transitive license inventories remain owned by the distribution
metadata and are not complete here.

| Runner/job evidence | Direct package versions observed |
| --- | --- |
| Ubuntu 26.04 quality job, run 47715489132, image 20261129.15.1 | build-essential 12.12ubuntu2.26.04.2; clang 1:21.1.6-71; cppcheck 2.19.0-3; uncrustify 0.78.1+dfsg1-1build1; shellcheck 0.11.0-2. |
| Ubuntu 26.04 BSD make job, run 47715489132, image 20261129.15.1 | bmake 20200710-17build1. |
| Windows MSYS2 job, run 47715489132 | mingw-w64-x86_64-gcc 16.2.0-7; mingw-w64-x86_64-binutils 2.47-5; make 4.4.1-3. Other requested utilities were already provided by the MSYS2 image and their exact versions were not logged. |
| FreeBSD 15.1 guest, run 47706432555 | bash 5.3.20_1; git 2.56.1_1; gmake 4.4.1_1; curl 8.23.0_1. Their package install completed, but the enclosing VM step timed out later during tests. |

The workflow also uses hosted runner images, SDKs, VM tooling, and rolling
system utilities whose exact versions vary by job. Preserve each run URL/ID
when using a snapshot; do not infer that it describes future runs or every
supported platform.

## Maintenance and security ownership

The compiler maintainer reviews first-party dependency decisions. Upstream
maintainers own upstream releases; Zov owns the pin and integration review.
Every add, replace, remove or pin change should identify the affected build
profile, supported platforms, license/notices, upstream security and maintenance
status, and a tested fallback or removal path. Vendored source keeps its own
notices and is not subject to first-party source rules.

Hosted runner images and package repositories are rolling inputs. CI is
therefore evidence for the recorded run, not a reproducible image lock. The
TinyCC gitlink and zovfmt package commit are immutable source pins; package
manifests lock project Git dependencies. Do not claim exact OS package versions
where the workflow installs the runner's current package.

## Current portability and migration notes

- First-party root rules now use POSIX make/sh; `tools/compiler.mk` invokes
  upstream TinyCC separately, which retains GNU make requirements. See
  [POSIX build CI](../.github/workflows/ci.yml).
- Feature-test macros are source-level on applicable POSIX host translation
  units. They do not prove API portability; guarded APIs and actual Linux,
  macOS, Windows and BSD checks remain necessary.
- CES/POSIX scans are lexical review aids, with known limitations documented in
  [checker scope](ces-checkers.md). Findings start report-only.
- Branch cutover status and the remaining protection/CI blockers are in
  [branch migration](branch-migration.md).

# CES dependency inventory

Baseline audited at `f156e727f1628b78aca5b2d010fee9296390bf59`. Treat this as
an inventory of existing dependencies and migration findings. Follow
[CES-007](../CES.md#protected-baseline) when changing them.

| Scope and dependency | Pin and license | Purpose, risk and exit |
| --- | --- | --- |
| Compiler and generated programs: ISO C99 compiler and target C runtime | System toolchain. CI covers GCC/MinGW-w64 and Apple Clang. Compiler and libc licenses vary by host. | Builds and links the bootstrap, compiler, generated code and native objects. macOS and Windows default to the system driver. Keep configurable CC and ZOV_CC and exercise system-driver builds. |
| Compiler and generated programs: libc, libm and POSIX host services | Target SDK/OS. POSIX.1-2017 is the portable host API baseline. | Provides allocation, math, file/process I/O and hosted services. Keep source portable and isolate OS APIs. See the [stdlib C inventory](stdlib-c-dependencies.md) for per-module dependencies, platform shims and migration paths. Freestanding code provides its own panic handler. |
| Embedded backend: TinyCC and libtcc1 | Git submodule at `e23dabed154a8495f3ac1ff3cc9d04fa1c207893`. See upstream COPYING, RELICENSING and file notices. | Default Linux/BSD backend at this baseline. Upstream build uses GNU make syntax, host C compiler and shell. Links libm and pthreads plus libdl on Linux, and ships support headers/library. Review upstream changes and preserve notices. `USE_LIBTCC=0` selects the system driver and omits TinyCC artifacts. |
| Generated C support and Zov std | In-tree at the compiler revision, BSD-2-Clause. | Runtime and ABI support stay BSD-licensed. See the stdlib inventory for generated program dependencies. Hosted code currently emits POSIX and glibc feature macros. Confirm each use before reducing the hosted preamble. |
| Native backend and platform tooling | In-tree GPL-3.0-only native emitters with system SDKs, linkers and test inspection tools. | ELF, Mach-O and COFF emitters rely on the target ABI and system linker. GNU/binutils or Apple developer tools are used by target-specific checks. Keep the C99 default and see the [target matrix](native-backend-targets.md). |
| First-party build and packaging | System make, sh and utilities. Current make requires GNU extensions. Git (GPL-2.0-only) fetches submodules and creates source archives. | Shell recipes also use tar/gzip, install, readlink and mktemp, which require platform review. GNU tar, gzip, coreutils and GNU make typically use GPL-3.0-or-later. Prefer system equivalents and verify archives and modes on each target. |
| Installer and package networking | Shell uses the host curl (curl license) or local archives. Windows installer uses host PowerShell (PowerShell 7 is MIT). Integrated package manager uses Git for Git packages. | Keep local artifact installs and pinned Git revisions usable. Test network and extraction errors. Retain existing shell and Windows paths. |
| Test and release tooling | System Bash (GPL-3.0-or-later), compiler sanitizers and SDK inspection tools, Python 3 standard library (PSF), host utilities and GitHub CLI (MIT). | Test/release tools are separate from normal compiler builds. The existing FreeBSD job installs GNU make and coreutils. Replace accidental dependencies with portable calls or narrow platform exceptions. |
| PR quality tooling | zovfmt at `d73670e3b36ad8e89f1bbd06ab936b40f7bd942e` (GPL-3.0-only), Ubuntu Uncrustify (GPL-2.0-or-later), Cppcheck (GPL-3.0-or-later) and Python 3 stdlib tooling. | Review updates and verify effect on the formatting commit and one PR report. These tools remain developer and CI dependencies. |
| Hosted CI | Versions declared in [CI](../.github/workflows/ci.yml) and [release](../.github/workflows/release.yml), including checkout, artifact upload/download, github-script, MSYS2, FreeBSD VM and GitHub release actions. Check upstream notices at the selected revision. | Review action changes and permissions. Build, test and packaging commands should remain reproducible outside the hosted runner. |
| Ecosystem adapters | Pinned separately by each repository. | The documentation site uses Astro/Starlight. Editor integrations use their host platform SDKs and language adapters. These do not participate in compiler bootstrap. |
| Experimental C++ and GPU | No compiler dependency selected or required. | Record optional toolchain/runtime versions and licenses in the approved RFC before introducing a dependency. Preserve the C-only CPU path. |

## Current portability findings

- GNU-only make conditionals, functions, assignments, pattern rules and phony
  targets are concentrated in the root Makefile. TinyCC independently requires
  GNU syntax. Keep separate verification for each.
- The C host audit found existing feature macros in the driver, module and import
  loaders, native debug/ELF/Mach-O, package code, entry point and platform adapter.
  The diagnostic path uses `unistd.h` on POSIX. Guard Windows and target object
  headers at their existing boundaries and verify C99 diagnostics on real hosts.
- `include/common.h` and the BSD compatibility header use guarded compiler
  attributes. The C import parser also recognizes compiler-extension spellings as
  input. Those spellings do not by themselves require a compiler extension.
- GitHub PR synchronization runs quality checks for each new commit. Formatter
  commits from the workflow token use a manual dispatch to rerun CI. The existing
  comment job only handles same-repository PR events, so a formatter dispatch
  needs explicit handling before claiming a report for the new head.

## Ownership and security review

The compiler maintainer (@entropiee12) owns the dependency decisions below and
records approval in the updating PR. Upstream ownership remains with each
dependency's maintainers.

| Dependency scope | Alternatives to evaluate | Review evidence to record |
| --- | --- | --- |
| System compiler, SDK, libc, libm and linker | GCC or Clang and the target's system SDK and linker | Record the supported versions, OS or toolchain advisories that affect the build, and strict C99 and ABI tests. |
| TinyCC and its runtime | System-driver profile with USE_LIBTCC=0 | Inspect the pinned revision and upstream changes, security fixes, notices, and generated-program artifacts. |
| Zov std and generated support | Narrower hosted shims or freestanding support where appropriate | Review public ABI and unsafe API boundaries, preserve BSD notices, and run the relevant generated-code tests. |
| Native backend and inspection tools | C99 backend and equivalent target-specific inspection utilities | Review object-format and linker changes against the supported target matrix and run ABI fixtures. |
| Build, package and install tools | Host make/sh and available equivalent utilities, local installer archives and system drivers | Verify error handling, archive contents and modes, downloaded-input checks, and supported hosts. |
| Test, release and PR quality tools | Existing developer toolchain or a standard-library implementation | Verify exact pins or runner package versions, update provenance, permissions, and smoke and regression output. |
| Hosted CI and ecosystem adapters | Local commands and existing platform adapters | Review action and package notices, provenance, token scope, and affected adapter tests. |
| Future C++ or GPU alternatives | The C-only CPU path | Record the approved RFC, upstream support and security policy, and the removal path before adoption. |

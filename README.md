<p align="center">
  <img src="https://zov-lang.pages.dev/assets/zovi/white-transparent/zovi-white-transparent-512.png" alt="Zovi, the Zov mascot" width="160" />
</p>

<h1 align="center">Zov</h1>

<p align="center">
  <a href="https://github.com/entropiee12/zov/actions/workflows/ci.yml"><img src="https://github.com/entropiee12/zov/actions/workflows/ci.yml/badge.svg" alt="CI" /></a>
  <a href="https://github.com/entropiee12/zov/releases"><img src="https://img.shields.io/github/v/release/entropiee12/zov" alt="Latest release" /></a>
  <a href="LICENSE_GPLv3"><img src="https://img.shields.io/badge/compiler%20%26%20package%20manager-GPLv3%20only-blue" alt="Compiler and package manager: GPLv3 only" /></a>
  <a href="LICENSE_BSD-2"><img src="https://img.shields.io/badge/std%20%26%20runtime%20headers-BSD--2--Clause-blue" alt="Standard library and runtime headers: BSD-2-Clause" /></a>
  <a href="LICENSE_CC-BY-4.0"><img src="https://img.shields.io/badge/documentation%20prose-CC--BY--4.0-blue" alt="Documentation prose: CC-BY-4.0" /></a>
  <a href="https://zov-lang.pages.dev/"><img src="https://img.shields.io/badge/docs-Pandoc%20%2B%20Djot-845EF7" alt="Documentation built with Pandoc and Djot" /></a>
</p>

Zov is an experimental systems programming language. Its default backend emits ISO C99; an experimental native backend supports a limited hosted subset. Its toolchain includes ownership and borrow checks, project builds, and package management.

## Benchmarks

On this Intel Core i7-1068NG7 host (macOS 26.7.5), these checked two-million-iteration loops had the following median times over nine runs:

| Workload | Target | Build (ms) | Run (ms) |
| --- | --- | ---: | ---: |
| Integer sum | Zov C99 / embedded TinyCC | 289.484 | 86.012 |
| Integer sum | Zov emitted C / Clang 17 | 402.356 + 67.262 emission | 66.706 |
| Integer sum | Handwritten C99 / Clang 17 | 421.279 | 65.882 |
| Integer sum | Rust 1.100.0 | 1,367.092 | 68.161 |
| Integer sum | Lean 4 generated C / `leanc` | 4,179.787 | 116.946 |
| Integer sum | Goose v2026.6 / Clang 17 | 2,424.813 | 68.683 |
| Dot product | Zov C99 / embedded TinyCC | 360.550 | 70.856 |
| Dot product | Zov emitted C / Clang 17 | 470.640 + 90.738 emission | 66.895 |
| Dot product | Handwritten C99 / Clang 17 | 413.512 | 60.346 |
| Dot product | Rust 1.100.0 | 1,298.339 | 61.133 |
| Dot product | Lean 4 generated C / `leanc` | 3,374.065 | 106.280 |
| Dot product | Goose v2026.6 / Clang 17 | 1,830.232 | 56.399 |

Both loop shapes failed native compilation with the same mutable-local lowering diagnostic, recorded once per attempt; all other targets completed. A separate, narrow five-million-call fixture measured native O1 at 94.446 ms and Zov C99 release at 88.050 ms. The compilers use different optimization pipelines and these microbenchmarks do not predict application performance. See [full build and runtime metrics, caveats, and rerun commands](bench/RESULTS.md). A [manual GitHub Actions workflow](.github/workflows/benchmarks.yml) runs the supported Linux subset on demand and uploads its Markdown report.

## Install

### Linux, macOS, and FreeBSD

```sh
curl -fsSL https://raw.githubusercontent.com/entropiee12/zov/HEAD/install.sh | sh
```

Supports x86-64 and ARM64 on Linux and macOS, and x86-64 on FreeBSD. The
default install prefix is `/usr/local`; the installer uses `sudo` when needed.

### Windows

Run the PowerShell installer:

```powershell
Invoke-WebRequest https://raw.githubusercontent.com/entropiee12/zov/HEAD/install.ps1 -OutFile install.ps1
.\install.ps1 -AddToPath
```

Windows releases support x86-64. The default install folder is under your
user profile; `-AddToPath` adds its `bin` folder to your user PATH.

### Installer arguments

- `--version TAG` / `-Version TAG` — release (default: latest)
- `--prefix DIR` / `-Prefix DIR` — install folder
- `--from-dir DIR` / `-FromDir DIR` — local release files

Or [build from source](https://zov-lang.pages.dev/getting-started/).

## Try Zov

```sh
zov init hello
cd hello
zov run
```

For a single source file:

```sh
zov hello.zov -o hello
./hello
```

## Companion tools

The `zov fmt`, `zov lint`, and `zov doc` commands forward their arguments to
the companion executables `zovfmt`, `zovlint`, and `zovdoc`. Install the
corresponding tool using its repository's instructions, then add the install
prefix's `bin` directory to `PATH`:

- [`zovfmt`](https://github.com/entropiee12/zovfmt) formats Zov source.
- [`zovlint`](https://github.com/entropiee12/zovlint) checks Zov source.
- [`zovdoc`](https://github.com/entropiee12/zovdoc) generates API references.

For example, after installing `zovdoc` under `~/.local`, use
`PATH="$HOME/.local/bin:$PATH" zov doc --help`.

## Resources

- [Documentation](https://zov-lang.pages.dev/) — installation, language guide, toolchain, packages, and production-readiness status
- [Zovi brand guide](https://zov-lang.pages.dev/about/brand/)
- [Language server](https://github.com/entropiee12/zov-lsp)
- [Editor extensions](https://github.com/entropiee12/zov-extensions) — VS Code, Zed, and IntelliJ
- [Releases](https://github.com/entropiee12/zov/releases)
- [Issues](https://github.com/entropiee12/zov/issues)

- **Status** — Experimental. CI and review do not establish production readiness.
- **Authorship** — [AI usage and authorship](https://zov-lang.pages.dev/about/ai-usage/)
## Licensing by component

- **Compiler and native package manager** are licensed under [GPLv3 only](LICENSE_GPLv3).
- **Standard library and runtime headers** are licensed under [BSD-2-Clause](LICENSE_BSD-2).
- **Documentation prose** is licensed under [CC-BY-4.0](LICENSE_CC-BY-4.0).
- **Zov™ visual branding assets** are covered by [Zov Brand Usage License 1.0](LICENSE_BRAND). The project claims Zov™ and Zovi™ as trademarks; ™ indicates a trademark claim and does not indicate registration. The license identifier is `LicenseRef-ZOV-Brand-Usage-1.0`; it is not SPDX-listed or OSI-approved.

See the [licensing guide](docs/licensing.md) for TinyCC notices and terms that apply to compiled programs.

See [CES.md](CES.md) for compiler engineering standards and
[CONTRIBUTING.md](CONTRIBUTING.md) for contribution and pull request procedures.

## Contributors

<a href="https://github.com/entropiee12/zov/graphs/contributors"><img src="https://contrib.rocks/image?repo=entropiee12/zov" alt="Contributors" width="25" /></a>

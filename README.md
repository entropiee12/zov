<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://zov-lang.pages.dev/assets/zovi/white-transparent/zovi-white-transparent-512.png" />
    <img src="https://zov-lang.pages.dev/assets/zovi/black-transparent/zovi-black-transparent-512.png" alt="Zovi, the Zov mascot" width="160" />
  </picture>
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

Both installers accept a release version, an install location, or a local
directory of release files. Use `--version TAG`, `--prefix DIR`, and
`--from-dir DIR` on Linux, macOS, and FreeBSD; use `-Version TAG`,
`-Prefix DIR`, and `-FromDir DIR` on Windows. The default version is the
latest release. A local directory must contain the platform archive and
`SHA256SUMS`.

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

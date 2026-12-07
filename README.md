# Zov

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://zov-lang.pages.dev/assets/zovi/white-transparent/zovi-white-transparent-512.png">
    <img src="https://zov-lang.pages.dev/assets/zovi/black-transparent/zovi-black-transparent-512.png" alt="Zovi, the Zov mascot" width="160" />
  </picture>
</p>

[![CI](https://github.com/entropiee12/zov/actions/workflows/ci.yml/badge.svg)](https://github.com/entropiee12/zov/actions/workflows/ci.yml)
[![Latest release](https://img.shields.io/github/v/release/entropiee12/zov)](https://github.com/entropiee12/zov/releases)
[![Compiler and package manager: GPLv3 only](https://img.shields.io/badge/compiler%20%26%20package%20manager-GPLv3%20only-blue)](LICENSE_GPLv3)
[![Standard library and runtime headers: BSD-2-Clause](https://img.shields.io/badge/std%20%26%20runtime%20headers-BSD--2--Clause-blue)](LICENSE_BSD-2)
[![Documentation prose: CC-BY-4.0](https://img.shields.io/badge/documentation%20prose-CC--BY--4.0-blue)](LICENSE_CC-BY-4.0)
[![Documentation](https://img.shields.io/badge/docs-Starlight-845EF7)](https://zov-lang.pages.dev/)

Zov is an experimental systems programming language that compiles to ISO C99. Its toolchain includes ownership and borrow checks, project builds, and package management.

## Install

### Linux, macOS, and BSD

```sh
curl -fsSL https://raw.githubusercontent.com/entropiee12/zov/HEAD/install.sh | sh
```

The shell installer supports `--prefix DIR`, `--version TAG`, and `--from-dir DIR`.

### Windows

Download and run the PowerShell installer:

```powershell
Invoke-WebRequest https://raw.githubusercontent.com/entropiee12/zov/HEAD/install.ps1 -OutFile install.ps1
.\install.ps1 -AddToPath
```

It installs to your user profile by default. Use `-Version TAG`, `-Prefix DIR`, or `-FromDir DIR` to customize the install. Windows releases currently target x86-64.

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

## Resources

- [Documentation](https://zov-lang.pages.dev/) — installation, language guide, toolchain, packages, and production-readiness status
- [Language server](https://github.com/entropiee12/zov-lsp)
- [Editor extensions](https://github.com/entropiee12/zov-extensions) — VS Code, Zed, and IntelliJ
- [Releases](https://github.com/entropiee12/zov/releases)
- [Issues](https://github.com/entropiee12/zov/issues)

- **Status** — Experimental. CI and review do not establish production readiness.
- **Authorship** — [AI usage and authorship](https://zov-lang.pages.dev/about/ai-usage/)
## Licensing by component

- **Compiler and embedded package manager** are licensed under [GPLv3 only](LICENSE_GPLv3).
- **Standard library and runtime headers** are licensed under [BSD-2-Clause](LICENSE_BSD-2).
- **Documentation prose** is licensed under [CC-BY-4.0](LICENSE_CC-BY-4.0).

See the [licensing guide](docs/licensing.md) for TinyCC notices and terms that apply to compiled programs.

See [CES.md](CES.md) for compiler engineering standards and
[CONTRIBUTING.md](CONTRIBUTING.md) for contribution and pull request procedures.

## Thanks

Thanks to everyone contributing to the project.

<p>
  <a href="https://github.com/entropiee12" title="entropiee12"><img src="docs/assets/contributors/entropiee12.png" alt="entropiee12" width="40" height="40" align="middle" /></a>
</p>

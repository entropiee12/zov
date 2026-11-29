# Zov

[![CI](https://github.com/entropiee12/zov/actions/workflows/ci.yml/badge.svg?branch=master)](https://github.com/entropiee12/zov/actions/workflows/ci.yml)
[![Latest release](https://img.shields.io/github/v/release/entropiee12/zov)](https://github.com/entropiee12/zov/releases)
[![License](https://img.shields.io/github/license/entropiee12/zov)](LICENSE)
[![Documentation](https://img.shields.io/badge/docs-Starlight-845EF7)](https://entropiee12.github.io/zov-docs/)

Zov is an experimental systems programming language that compiles to ISO C99. Its toolchain includes ownership and borrow checks, project builds, and package management.

## Install

Install the latest stable release:

```sh
curl -fsSL https://raw.githubusercontent.com/entropiee12/zov/master/install.sh | sh
```

Or [build from source](https://entropiee12.github.io/zov-docs/getting-started/). The installer supports `--prefix DIR`, `--version TAG`, and `--from-dir DIR`.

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

- [Documentation](https://entropiee12.github.io/zov-docs/) — installation, language guide, toolchain, packages, and production-readiness status
- [Language server](https://github.com/entropiee12/zov-lsp)
- [Editor extensions](https://github.com/entropiee12/zov-extensions) — VS Code, Zed, and IntelliJ
- [Releases](https://github.com/entropiee12/zov/releases)
- [Issues](https://github.com/entropiee12/zov/issues)

Zov is experimental. Passing CI and human review do not prove compiler soundness or make it suitable for production workloads. See the [AI usage and authorship note](https://entropiee12.github.io/zov-docs/about/ai-usage/) for how the project is designed, implemented, and reviewed.


The compiler and embedded package manager are distributed under GPLv3. See the [licensing guide](docs/licensing.md) for the standard library, runtime, TinyCC, and release source archives.

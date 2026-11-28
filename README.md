# Zov

Zov is an experimental systems programming language that compiles to ISO C99. Its toolchain provides ownership and borrow checks, project builds, and package resolution.

**Version:** 0.9.0 · **Edition:** 2026 · **License:** BSD-2-Clause

## Install

Build from source on Linux or macOS with Git, Make, and a C compiler:

```sh
git clone --recurse-submodules https://github.com/entropiee12/zov.git
cd zov
make
./zov --version
sudo make install
```

The [releases](https://github.com/entropiee12/zov/releases) provide a single `zov-<platform>.tar.gz` per published platform. Install the latest stable release with:

```sh
curl -fsSL https://raw.githubusercontent.com/entropiee12/zov/master/install.sh | sh
```

The installer accepts `--prefix DIR`, `--version TAG` (for example `v0.9.0` or `nightly`), and `--from-dir DIR` for a local archive. Only platforms with a matching archive on the release page can use the prebuilt installer; build from source elsewhere. Review the script before piping it to a shell.

## Quick start

```sh
zov init hello
cd hello
zov run
```

Or compile a single file:

```zov
use std::io;

export fn main() i32 = {
    io::println("hello from Zov");
    return 0;
};
```

```sh
zov hello.zov -o hello
./hello
```

## One toolchain, two command modes

`zov` is the compiler and local project driver. `zov pkg` handles remote packages, lockfiles, and toolchains. The installation also creates `zovc → zov` and `sklad → zov` symlinks for existing scripts. These names are compatibility aliases, not separate compiler and package-manager binaries.

| Task | Command |
| --- | --- |
| Check or build a local project | `zov check`, `zov build` |
| Run a local project | `zov run` |
| Emit C99 | `zov --emit-c file.zov` |
| Fetch remote dependencies | `zov pkg fetch` |
| Add a dependency | `zov pkg add NAME --git URL` |
| Build with resolved dependencies | `zov pkg build` |
| Build using cached dependencies only | `zov pkg build --offline` |

The compiler path does not fetch remote dependencies. Package commands can use the network unless an offline option applies. The manifest's `zovc` minimum version field and the `sklad.lock` filename remain for compatibility.

## Documentation and development

Read the [Starlight documentation](https://entropiee12.github.io/zov-docs/) for setup, language rules, and tooling. The repository has detailed [ownership](docs/ownership.md), [standard library](docs/stdlib.md), [package commands](docs/packages.md), and [freestanding runtime](runtime/README.md) references.

The [language server](https://github.com/entropiee12/zov-lsp) and [VS Code, Zed, and IntelliJ extensions](https://github.com/entropiee12/zov-extensions) are separate repositories. Install them separately for editor support. The historical `v0.9.0` release archive included the language server; the rolling nightly and subsequent builds use this split.

See the [production readiness bar](docs/production-readiness.md) for the current status and release evidence required before describing Zov as production-ready. Before a PR, run `python3 pr_ready.py` to build, run tests, package the binaries, and check the installed commands. Run `python3 pr_ready.py --sanitize` for an additional sanitizer sweep where supported. CI is the final cross-platform check.

The human maintainer designs the language, compiler direction, and related tooling, and reviews proposed changes with a chatbot or coding agent. Agents implement substantial portions of code, tests, documentation, and repository work under human direction and review. Review does not establish compiler soundness or production readiness. See [AI usage and authorship](https://entropiee12.github.io/zov-docs/about/ai-usage/).

Zov remains experimental. Pin a compiler revision and test your workload and target platform before relying on it for production services. Report defects in the [issue tracker](https://github.com/entropiee12/zov/issues).

# Zov licensing

Zov uses component-specific licenses. See [LICENSING.md](../LICENSING.md) for the complete repository boundary and [LICENSES/](../LICENSES/) for canonical license texts.

GitHub's repository-level license metadata currently identifies BSD-2-Clause. That single detected license does not describe all component licenses; use the component table in `LICENSING.md`.

The compiler, integrated package manager, and native backend are GPL-3.0-only. The standard library, runtime, ABI support, generated support code, and support code or documentation examples explicitly marked BSD-2-Clause retain those terms. Documentation prose is CC-BY-4.0. TinyCC remains under its upstream terms in its submodule.

Compiling a program with Zov does not by itself change the program's license. If generated output includes Zov support code, that support code remains BSD-2-Clause. A future package registry service is independent of the integrated package manager, and its license is undecided.

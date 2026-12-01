# Licensing by component

This repository contains components with separate licenses. The license for a component is identified below and in its source subtree. Generated programs do not become GPL-licensed merely because they were compiled with Zov.

| Component | License | Scope |
| --- | --- | --- |
| Compiler, integrated package manager, and native backend | GPL-3.0-only | First-party compiler and package-manager implementation in `src/`, `include/`, and `tools/` where present |
| Standard library, runtime, ABI support, generated support code, and examples | BSD-2-Clause | `lib/std/`, `runtime/`, and explicitly marked support-code/example files |
| Documentation prose | CC-BY-4.0 | Documentation content in `docs/` |
| TinyCC | Upstream terms | The `vendor/tinycc` submodule, including its COPYING, RELICENSING, and individual source notices |

The GPL-3.0-only terms apply to the compiler implementation. Zov-generated applications do not inherit the compiler's GPL license. When an output includes first-party runtime or standard-library code, that code retains its BSD-2-Clause terms. Embedded third-party code keeps its own license and attribution.

The package manager integrated into the compiler follows GPL-3.0-only. A future package registry service is a separate component whose license remains undecided.

Do not remove or replace TinyCC notices. For TinyCC-linked distributions, include the upstream license and relicensing notices required by the pinned source.

Canonical license texts are in [LICENSES/](LICENSES/).

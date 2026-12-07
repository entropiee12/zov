# Licensing by component

This repository contains components with separate licenses. The license for a component is identified below and in its source subtree. Generated programs do not become GPL-licensed merely because they were compiled with Zov.

| Component | License | Scope |
| --- | --- | --- |
| Compiler, integrated package manager, and native backend | GPL-3.0-only | First-party compiler and integrated package-manager files identified by GPL-3.0-only SPDX headers |
| Standard library, runtime, ABI support, generated support code, and examples | BSD-2-Clause | `lib/std/`, `runtime/`, and explicitly marked support-code/example files |
| Documentation prose | CC-BY-4.0 | Documentation content in `docs/` |
| Official branding assets for The Zov Programming Language | Proposed ZBUL-1.0 | Only assets identified as covered by the brand license; draft pending maintainer and legal review |
| TinyCC | Upstream terms | The `vendor/tinycc` submodule, including its COPYING, RELICENSING, and individual source notices |

The GPL-3.0-only terms apply to the compiler implementation. Zov-generated applications do not inherit the compiler's GPL license. When an output includes first-party runtime or standard-library code, that code retains its BSD-2-Clause terms. Embedded third-party code keeps its own license and attribution.

The package manager integrated into the compiler follows GPL-3.0-only. A future package registry service is a separate component whose license remains undecided.

Do not remove or replace TinyCC notices. For TinyCC-linked distributions, include the upstream license and relicensing notices required by the pinned source.

Canonical license texts and notices are in [LICENSES/](LICENSES/), including the CC-BY-4.0 canonical legal-code link.

The proposed [ZOV Brand Usage License 1.0](LICENSES/ZOV-Brand-Usage-1.0.txt)
is a separate custom license for identified brand assets. It is not an
SPDX-listed or OSI-approved license. Its custom machine-readable identifier is
`LicenseRef-ZOV-Brand-Usage-1.0`. It is still a draft and does not change the
license of software or documentation.

# Zov compiler license

New releases distribute the Zov compiler and its embedded package manager
under GNU GPL version 3 only. See [LICENSE](../LICENSE) for the full terms.
The compiler implementation is in `src/` and `include/`. The embedded
package manager is in `tools/pkg/`.

Existing copyright notices and BSD-2-Clause permissions remain in place.
The standard library and runtime headers retain their BSD-2-Clause license.
See [the BSD-2-Clause notice](../LICENSES/BSD-2-Clause.txt).

Builds with `USE_LIBTCC=1` link TinyCC at the revision pinned in
`vendor/tinycc`. TinyCC's source files retain their upstream terms. See
`vendor/tinycc/COPYING`, `vendor/tinycc/RELICENSING`, and the individual
source notices. Linked binary archives include copies of the upstream
license and relicensing notices.

GitHub releases provide a matching `zov-source.tar.gz` beside the platform
binaries. It contains the exact compiler sources, the package manager, the
build scripts, and the pinned TinyCC source needed to build the distributed
binaries. Build from that archive with `make`, or select the system C99 path
with `make USE_LIBTCC=0`.

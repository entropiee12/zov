# Zov compiler license

New releases distribute the Zov compiler and its embedded package manager
under GNU GPL version 3 only. See [LICENSE_GPLv3](../LICENSE_GPLv3) for the full terms.
The compiler implementation is in `src/` and `include/`. The embedded
package manager is in `tools/pkg/`.

The [BSD-2-Clause notice](../LICENSE_BSD-2) covers the standard library
and runtime headers. Earlier code released under BSD-2-Clause keeps those
permissions. Preserve its copyright and license notices when redistributing
that code. The GPLv3-only terms above apply to new compiler releases as a
whole.

Compiling a program with Zov does not by itself place that program under
GPLv3. If you distribute a program that includes Zov runtime or standard
library code, follow the BSD-2-Clause terms for those components. Any other
code included in the output retains its own terms.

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

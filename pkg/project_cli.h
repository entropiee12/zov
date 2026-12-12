/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_PKG_PROJECT_CLI_H
#define ZOV_PKG_PROJECT_CLI_H

#include "pkg.h"
#include <stdio.h>

void pkg_native_project_print_tree(FILE *out, const Pkg *pkg,
                                   const PkgLock *lock,
                                   const char *const *package_dirs);

/* Run check with one resolved package directory per lock entry, in lock order.
 * The directories are normally returned by the shared fetch adapter. */
int pkg_native_project_check(const Pkg *pkg, const PkgLock *lock,
                             const char *const *package_dirs, int release);

/* Handle tree using an already resolved lockfile. Check must be dispatched
 * through pkg_native_project_check with resolved directories. Return -1 when
 * argv does not select tree. */
int pkg_native_project_cli(int argc, char **argv);

#endif

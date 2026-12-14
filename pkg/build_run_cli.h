/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_PKG_BUILD_RUN_CLI_H
#define ZOV_PKG_BUILD_RUN_CLI_H

#include "pkg.h"

/* Run zovc build/run after dependency resolution. package_dirs has one
 * materialized package directory for each lock entry, in lock order. The
 * trailing run arguments are joined into the one argument used by the legacy
 * package CLI; build ignores trailing arguments. */
int pkg_native_build_run(const char *command, const Pkg *pkg,
                         const PkgLock *lock,
                         const char *const *package_dirs, int release,
                         int run_argc, const char *const *run_argv);

#endif

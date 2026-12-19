/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_PKG_CLI_H
#define ZOV_PKG_CLI_H
#include "pkg.h"

/* Return -1 when the requested command is not part of the package CLI. */
int pkg_native_fetch_lock(int argc, char **argv);

/* Resolve remote dependencies offline using the project lock and cache.
 * The cache may be refreshed from verified archives. Returns 1 when no remote
 * dependencies need resolution, 0 on success and -1 on failure. */
int pkg_native_resolve_cached(const char *manifest, const char *const *omit,
                              size_t omit_count, PkgLock *lock, PkgError *error);

/* Build the current package offline for installation without rewriting its lock. */
int pkg_native_install_build(const char *compiler);

#endif

/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef ZOV_PKG_GIT_H
#define ZOV_PKG_GIT_H

#include "pkg.h"

/* Materialize a detached, immutable Git checkout under cache_root. */
int pkg_git_fetch(const PkgDep *dep, const char *cache_root,
                  const char *locked_commit, int offline,
                  char *package_dir, size_t package_dir_cap,
                  char *commit, size_t commit_cap, PkgError *error);

#endif /* ZOV_PKG_GIT_H */

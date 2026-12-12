/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_PKG_DOWNLOAD_H
#define ZOV_PKG_DOWNLOAD_H

#include <stddef.h>
#include "pkg.h"

/* Fetch URL into cache_dir, verifying its SHA-256 before publishing it.
 * Returns 0 on success and -1 on failure. error may be NULL. */
int pkg_download_verified(const char *url, const char *expected_sha256,
                          const char *cache_dir, char *cached_path,
                          size_t cached_path_cap, PkgError *error);

#endif

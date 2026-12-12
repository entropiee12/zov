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

/* Fetch a small HTTPS text resource into a caller-owned NUL-terminated buffer.
 * The final byte is reserved for the terminator; oversized input fails. */
int pkg_download_text(const char *url, char *text, size_t text_cap,
                      PkgError *error);

/* HTTPS-only variant for trusted toolchain release archives. Both the
 * initial request and every redirect must use HTTPS. */
int pkg_download_verified_https(const char *url,
                                const char *expected_sha256,
                                const char *cache_dir, char *cached_path,
                                size_t cached_path_cap, PkgError *error);

#endif

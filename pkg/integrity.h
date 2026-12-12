/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_PKG_INTEGRITY_H
#define ZOV_PKG_INTEGRITY_H

#include <stddef.h>
#include <stdint.h>

typedef struct PkgSha256 {
    uint32_t state[8];
    uint64_t bit_count;
    unsigned char block[64];
    size_t used;
} PkgSha256;

void pkg_sha256_init(PkgSha256 *ctx);
void pkg_sha256_update(PkgSha256 *ctx, const void *data, size_t len);
void pkg_sha256_final(PkgSha256 * ctx, unsigned char digest[32]);
void pkg_sha256_hex(const unsigned char digest[32], char hex[65]);
int pkg_sha256_file(const char *path, char hex[65]);
int pkg_sha256_valid_hex(const char *hex);

#endif

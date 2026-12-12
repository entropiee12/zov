/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef _WIN32
#define _XOPEN_SOURCE 700
#define _POSIX_C_SOURCE 200809L
#endif
#include "../pkg/download.h"
#include "../pkg/integrity.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <unistd.h>
#else
#include <direct.h>
#include <process.h>
#define rmdir _rmdir
#endif

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    assert(fwrite(text, 1, strlen(text), f) == strlen(text));
    assert(fclose(f) == 0);
}

static void read_text(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    size_t n;
    assert(f != NULL);
    n = fread(buf, 1, cap - 1, f);
    assert(!ferror(f));
    buf[n] = 0;
    assert(fclose(f) == 0);
}

int main(void)
{
    char root[256];
    char source[512], cache[512], url[1024], result[1024], hash[65], data[128];
    PkgError error;
    PkgSha256 sha;
    unsigned char digest[32];
    const char payload[] = "verified archive bytes\n";
    const char *valid = "98430c8afc48f3648083e852e5a06bc9ec0bc861f518682ff854d235d2a1418d";

#ifndef _WIN32
    assert(snprintf(root, sizeof(root), "/tmp/zov-pkg-download-%ld", (long)getpid()) < (int)sizeof(root));
    assert(mkdir(root, 0700) == 0);
#else
    assert(snprintf(root, sizeof(root), "zov-pkg-download-%ld", (long)_getpid()) < (int)sizeof(root));
    assert(_mkdir(root) == 0);
#endif
    assert(snprintf(source, sizeof(source), "%s/source.tar", root) < (int)sizeof(source));
    assert(snprintf(cache, sizeof(cache), "%s/cache", root) < (int)sizeof(cache));
    assert(snprintf(url, sizeof(url), "file://%s", source) < (int)sizeof(url));
    write_text(source, payload);

    pkg_sha256_init(&sha);
    pkg_sha256_update(&sha, payload, sizeof(payload) - 1);
    pkg_sha256_final(&sha, digest);
    pkg_sha256_hex(digest, hash);
    assert(strcmp(hash, valid) == 0);

    assert(pkg_download_verified(url, hash, cache, result, sizeof(result), &error) == 0);
    assert(error.code == PKG_ERROR_NONE);
    assert(strstr(result, hash) != NULL);
    read_text(result, data, sizeof(data));
    assert(strcmp(data, payload) == 0);

    /* A valid cache entry is reused even if the source is no longer available. */
    assert(pkg_download_verified("file:///missing-source", hash, cache,
                                 result, sizeof(result), &error) == 0);

    assert(pkg_download_verified(url, "bad", cache, result, sizeof(result), &error) < 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(pkg_download_verified(url,
                                 "0000000000000000000000000000000000000000000000000000000000000000",
                                 cache, result, sizeof(result), &error) < 0);
    assert(error.code == PKG_ERROR_VALUE);
    read_text(result, data, sizeof(data));
    assert(strcmp(data, payload) == 0);

    /* Re-hashing catches a modified cache and a verified fetch repairs it. */
    write_text(result, "tampered\n");
    assert(pkg_download_verified(url, hash, cache, result, sizeof(result), &error) == 0);
    read_text(result, data, sizeof(data));
    assert(strcmp(data, payload) == 0);

    remove(result);
    remove(source);
    rmdir(cache);
    rmdir(root);
    puts("pkg download tests passed");
    return 0;
}

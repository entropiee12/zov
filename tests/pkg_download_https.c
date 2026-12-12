/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "../pkg/download.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define test_mkdir(path, mode) _mkdir(path)
#define access _access
#define F_OK 0
#else
#include <unistd.h>
#define test_mkdir(path, mode) mkdir(path, mode)
#endif

static const char expected_hash[] =
    "98430c8afc48f3648083e852e5a06bc9ec0bc861f518682ff854d235d2a1418d";
static const char expected_payload[] = "verified archive bytes\n";

static void read_payload(const char *path)
{
    char data[64];
    FILE *file = fopen(path, "rb");
    size_t n;
    assert(file != NULL);
    n = fread(data, 1, sizeof(data) - 1, file);
    assert(!ferror(file));
    data[n] = '\0';
    assert(fclose(file) == 0);
    assert(strcmp(data, expected_payload) == 0);
}

static void set_test_cainfo(const char *path)
{
#ifdef _WIN32
    assert(_putenv_s("ZOV_PKG_TEST_CAINFO", path) == 0);
#else
    assert(setenv("ZOV_PKG_TEST_CAINFO", path, 1) == 0);
#endif
}

int main(int argc, char **argv)
{
    char https_valid[512], https_downgrade[512], http_redirect[512];
    char https_cache[512], http_cache[512], downgrade_cache[512];
    char file_cache[512], file_source[512], file_url[1024];
    char cached[1024];
    PkgError error;
    FILE *file;
    size_t i;
    assert(argc == 5);
    assert(test_mkdir(argv[3], 0700) == 0);
    assert(snprintf(https_valid, sizeof(https_valid),
                    "https://localhost:%s/valid", argv[1])
           < (int)sizeof(https_valid));
    assert(snprintf(https_downgrade, sizeof(https_downgrade),
                    "https://localhost:%s/downgrade", argv[1])
           < (int)sizeof(https_downgrade));
    assert(snprintf(http_redirect, sizeof(http_redirect),
                    "http://127.0.0.1:%s/redirect", argv[2])
           < (int)sizeof(http_redirect));
    assert(snprintf(https_cache, sizeof(https_cache), "%s/https", argv[3])
           < (int)sizeof(https_cache));
    assert(snprintf(http_cache, sizeof(http_cache), "%s/http", argv[3])
           < (int)sizeof(http_cache));
    assert(snprintf(downgrade_cache, sizeof(downgrade_cache), "%s/downgrade",
                    argv[3])
           < (int)sizeof(downgrade_cache));
    assert(test_mkdir(https_cache, 0700) == 0);
    assert(test_mkdir(http_cache, 0700) == 0);
    assert(test_mkdir(downgrade_cache, 0700) == 0);
    assert(snprintf(file_cache, sizeof(file_cache), "%s/file", argv[3])
           < (int)sizeof(file_cache));
    assert(snprintf(file_source, sizeof(file_source), "%s/release.tar", argv[3])
           < (int)sizeof(file_source));
    assert(test_mkdir(file_cache, 0700) == 0);
    file = fopen(file_source, "wb");
    assert(file != NULL);
    assert(fwrite(expected_payload, 1, strlen(expected_payload), file)
           == strlen(expected_payload));
    assert(fclose(file) == 0);
#ifdef _WIN32
    for (i = 0; file_source[i]; ++i)if (file_source[i] == '\\')file_source[i] = '/';
    assert(snprintf(file_url, sizeof(file_url), "file:///%s", file_source)
           < (int)sizeof(file_url));
#else
    (void)i;
    assert(snprintf(file_url, sizeof(file_url), "file://%s", file_source)
           < (int)sizeof(file_url));
#endif
    set_test_cainfo(argv[4]);

    if (pkg_download_verified_https(https_valid, expected_hash, https_cache,
                                    cached, sizeof(cached), &error) != 0) {
        fprintf(stderr, "HTTPS fixture failed: %s\n", error.message);
        return 1;
    }
    read_payload(cached);

    assert(pkg_download_verified_https(https_downgrade, expected_hash,
                                      downgrade_cache, cached, sizeof(cached),
                                      &error) < 0);
    assert(error.code != PKG_ERROR_NONE);
    assert(snprintf(cached, sizeof(cached), "%s/%s", downgrade_cache,
                    expected_hash) < (int)sizeof(cached));
    assert(access(cached, F_OK) != 0);

    /* Package downloads keep their existing HTTP redirect policy. */
    assert(pkg_download_verified(http_redirect, expected_hash, http_cache,
                                 cached, sizeof(cached), &error) == 0);
    read_payload(cached);

    /* Strict mode rejects HTTP before beginning a transfer. */
    assert(pkg_download_verified_https(http_redirect, expected_hash,
                                       downgrade_cache, cached, sizeof(cached),
                                       &error) < 0);
    assert(error.code == PKG_ERROR_VALUE);

    /* Deterministic local release fixtures work only in test builds. */
    assert(pkg_download_verified_https(file_url, expected_hash, file_cache,
                                       cached, sizeof(cached), &error) == 0);
    read_payload(cached);
    puts("pkg HTTPS toolchain download policy tests passed");
    return 0;
}

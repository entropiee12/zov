/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#define _POSIX_C_SOURCE 200809L

#include "../pkg/build_run_cli.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char captured[32][256];
static size_t captured_count;
static int child_status;

int zov_run_argv(const char *path, char *const argv[])
{
    assert(strcmp(path, "test-zovc") == 0);
    captured_count = 0;
    while (argv[captured_count]) {
        assert(captured_count < 32);
        snprintf(captured[captured_count], sizeof(captured[0]), "%s",
                 argv[captured_count]);
        captured_count++;
    }
    return child_status;
}

int main(void)
{
    Pkg pkg = {0};
    PkgLock lock = {0};
    PkgLockEntry entries[2] = {{0}};
    const char *dirs[] = {"/cache/a", "/cache/path with spaces"};
    const char *run_argv[] = {"--", "argument with spaces", "quote'"};

    strcpy(pkg.edition, "2026");
    lock.packages.items = entries;
    lock.packages.len = 2;
    strcpy(entries[0].name, "remote");
    strcpy(entries[1].name, "local");
#ifdef _WIN32
    assert(_putenv_s("ZOVC", "test-zovc") == 0);
#else
    assert(setenv("ZOVC", "test-zovc", 1) == 0);
#endif

    child_status = 17;
    assert(pkg_native_build_run("build", &pkg, &lock, dirs, 1,
                                0, NULL) == 17);
    assert(captured_count == 9);
    assert(strcmp(captured[0], "test-zovc") == 0);
    assert(strcmp(captured[1], "build") == 0);
    assert(strcmp(captured[2], "--edition") == 0);
    assert(strcmp(captured[3], "2026") == 0);
    assert(strcmp(captured[4], "--release") == 0);
    assert(strcmp(captured[5], "--pkg") == 0);
    assert(strcmp(captured[6], "remote=/cache/a") == 0);
    assert(strcmp(captured[7], "--pkg") == 0);
    assert(strcmp(captured[8], "local=/cache/path with spaces") == 0);

    assert(pkg_native_build_run("build", &pkg, &lock, dirs, 0,
                                1, NULL) == 17);
    assert(captured_count == 8);

    assert(pkg_native_build_run("run", &pkg, &lock, dirs, 0,
                                3, run_argv) == 17);
    assert(captured_count == 9);
    assert(strcmp(captured[1], "run") == 0);
    assert(strcmp(captured[4], "--pkg") == 0);
    assert(strcmp(captured[7], "local=/cache/path with spaces") == 0);
    assert(strcmp(captured[8], " -- argument with spaces quote'") == 0);

    assert(pkg_native_build_run("run", &pkg, &lock, NULL, 0,
                                0, NULL) == 1);
    assert(pkg_native_build_run("unknown", &pkg, &lock, dirs, 0,
                                0, NULL) == 1);
    assert(pkg_native_build_run("run", &pkg, &lock, dirs, 0,
                                1, NULL) == 1);
    return 0;
}

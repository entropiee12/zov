/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#define _POSIX_C_SOURCE 200809L

#include "../pkg/build_run_cli.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char captured[600][1280];
static size_t captured_count;
static int child_status;

int zov_run_argv(const char *path, char *const argv[])
{
    assert(strcmp(path, "test-zovc") == 0);
    captured_count = 0;
    while (argv[captured_count]) {
        assert(captured_count < 600);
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
    PkgLockEntry entries[2];
    memset(entries, 0, sizeof entries);
    const char *dirs[] = {"/cache/a", "/cache/path with spaces"};
    const char *run_argv[] = {"--", "argument with spaces", "quote'", "",
                              "--release", "--offline", "$(echo unsafe);"};

    strcpy(pkg.edition, "2026");
    lock.packages.items = entries;
    lock.packages.len = 2;
    strcpy(entries[0].name, "remote");
    strcpy(entries[1].name, "local");
    child_status = 17;
    assert(pkg_native_build_run("build", "test-zovc", &pkg, &lock, dirs, 1,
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

    assert(pkg_native_build_run("build", "test-zovc", &pkg, &lock, dirs, 0,
                                1, NULL) == 17);
    assert(captured_count == 8);

    assert(pkg_native_build_run("run", "test-zovc", &pkg, &lock, dirs, 0,
                                7, run_argv) == 17);
    assert(captured_count == 16);
    assert(strcmp(captured[1], "run") == 0);
    assert(strcmp(captured[4], "--pkg") == 0);
    assert(strcmp(captured[7], "local=/cache/path with spaces") == 0);
    assert(strcmp(captured[8], "--") == 0);
    for (size_t i = 0; i < 7; ++i)
        assert(strcmp(captured[9 + i], run_argv[i]) == 0);

    assert(pkg_native_build_run("run", "test-zovc", &pkg, &lock, dirs, 0,
                                0, NULL) == 17);
    assert(captured_count == 9);
    assert(strcmp(captured[8], "--") == 0);

    PkgLock large_lock = {0};
    PkgLockEntry *large_entries = calloc(180, sizeof(*large_entries));
    const char **large_dirs = calloc(180, sizeof(*large_dirs));
    char dir_names[180][32];
    assert(large_entries != NULL && large_dirs != NULL);
    large_lock.packages.items = large_entries;
    large_lock.packages.len = 180;
    for (size_t i = 0; i < large_lock.packages.len; ++i) {
        snprintf(large_entries[i].name, sizeof(large_entries[i].name),
                 "dep%lu", (unsigned long)i);
        snprintf(dir_names[i], sizeof(dir_names[i]), "/cache/dep%lu",
                 (unsigned long)i);
        large_dirs[i] = dir_names[i];
    }
    assert(pkg_native_build_run("run", "test-zovc", &pkg, &large_lock, large_dirs, 0,
                                7, run_argv) == 17);
    assert(captured_count == 2 + (pkg.edition[0] ? 2 : 0)
                              + 2 * large_lock.packages.len + 1 + 7);
    assert(strcmp(captured[1], "run") == 0);
    assert(strcmp(captured[captured_count - 1], "$(echo unsafe);") == 0);
    free(large_entries);
    free(large_dirs);

    assert(pkg_native_build_run("run", "test-zovc", &pkg, &lock, NULL, 0,
                                0, NULL) == 1);
    assert(pkg_native_build_run("unknown", "test-zovc", &pkg, &lock, dirs, 0,
                                0, NULL) == 1);
    assert(pkg_native_build_run("run", "test-zovc", &pkg, &lock, dirs, 0,
                                1, NULL) == 1);
    return 0;
}

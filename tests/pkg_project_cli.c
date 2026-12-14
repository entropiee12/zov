/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#define _POSIX_C_SOURCE 200809L

#include "../pkg/project_cli.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char captured[600][1280];
static size_t captured_count;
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
    return 0;
}

static void assert_stream(FILE *file, const char *expected)
{
    char actual[1024];
    size_t n;
    rewind(file);
    n = fread(actual, 1, sizeof(actual) - 1, file);
    actual[n] = '\0';
    if (strcmp(actual, expected) != 0) {
        fprintf(stderr, "tree output mismatch\nexpected:\n%s\nactual:\n%s\n",
                expected, actual);
    }
    assert(strcmp(actual, expected) == 0);
    fclose(file);
}

int main(void)
{
    Pkg pkg = {0};
    PkgLock lock = {0};
    FILE *out;

    strcpy(pkg.name, "sample");
    strcpy(pkg.version, "1.2.3");
    strcpy(pkg.edition, "2026");
#ifdef _WIN32
    assert(_putenv_s("ZOVC", "test-zovc") == 0);
#else
    assert(setenv("ZOVC", "test-zovc", 1) == 0);
#endif
    out = tmpfile();
    assert(out != NULL);
    pkg_native_project_print_tree(out, &pkg, &lock, NULL);
    assert_stream(out, "sample v1.2.3\n");

    PkgLockEntry entries[4];
    memset(entries, 0, sizeof entries);
    lock.packages.items = entries;
    lock.packages.len = 3;
    strcpy(entries[0].id, "root/local");
    strcpy(entries[0].parent_id, "root");
    strcpy(entries[0].name, "local");
    entries[0].source_type = PKG_DEP_SOURCE_PATH;
    strcpy(entries[0].path, "vendor/local");
    strcpy(entries[1].id, "root/remote");
    strcpy(entries[1].parent_id, "root");
    strcpy(entries[1].name, "remote");
    entries[1].source_type = PKG_DEP_SOURCE_GIT;
    strcpy(entries[1].git, "https://example.invalid/remote.git");
    strcpy(entries[1].commit, "0123456789abcdef");
    strcpy(entries[2].id, "root/archive");
    strcpy(entries[2].parent_id, "root");
    strcpy(entries[2].name, "archive");
    entries[2].source_type = PKG_DEP_SOURCE_URL;
    strcpy(entries[2].url, "https://example.invalid/archive.tar.gz");
    const char *package_dirs[] = {"/tmp/vendor/local", "/tmp/cache/remote",
                                  "/tmp/cache/archive", "/tmp/cache/transitive"};

    out = tmpfile();
    assert(out != NULL);
    pkg_native_project_print_tree(out, &pkg, &lock, package_dirs);
    assert_stream(out,
        "sample v1.2.3\n"
        "├── local (path: /tmp/vendor/local)\n"
        "├── remote (git: https://example.invalid/remote.git @ 0123456789abcdef)\n"
        "└── archive (url: https://example.invalid/archive.tar.gz)\n");

    strcpy(entries[3].id, "root/remote/transitive");
    strcpy(entries[3].parent_id, "root/remote");
    strcpy(entries[3].name, "transitive");
    entries[3].source_type = PKG_DEP_SOURCE_PATH;
    strcpy(entries[3].path, "vendor/transitive");
    lock.packages.len = 4;
    out = tmpfile();
    assert(out != NULL);
    pkg_native_project_print_tree(out, &pkg, &lock, package_dirs);
    assert_stream(out,
        "sample v1.2.3\n"
        "├── local (path: /tmp/vendor/local)\n"
        "├── remote (git: https://example.invalid/remote.git @ 0123456789abcdef)\n"
        "│   └── transitive (path: /tmp/cache/transitive)\n"
        "└── archive (url: https://example.invalid/archive.tar.gz)\n");
    lock.packages.len = 3;

    assert(pkg_native_project_check(&pkg, &lock, package_dirs, 1) == 0);
    assert(captured_count == 11);
    assert(strcmp(captured[0], "test-zovc") == 0);
    assert(strcmp(captured[1], "check") == 0);
    assert(strcmp(captured[2], "--edition") == 0);
    assert(strcmp(captured[3], "2026") == 0);
    assert(strcmp(captured[4], "--release") == 0);
    assert(strcmp(captured[5], "--pkg") == 0);
    assert(strcmp(captured[6], "local=/tmp/vendor/local") == 0);
    assert(strcmp(captured[7], "--pkg") == 0);
    assert(strcmp(captured[8], "remote=/tmp/cache/remote") == 0);
    assert(strcmp(captured[9], "--pkg") == 0);
    assert(strcmp(captured[10], "archive=/tmp/cache/archive") == 0);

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
    assert(pkg_native_project_check(&pkg, &large_lock, large_dirs, 0) == 0);
    assert(captured_count == 2 + 2 + 2 * large_lock.packages.len);
    assert(strcmp(captured[captured_count - 2], "--pkg") == 0);
    assert(strcmp(captured[captured_count - 1], "dep179=/cache/dep179") == 0);
    free(large_entries);
    free(large_dirs);

    return 0;
}

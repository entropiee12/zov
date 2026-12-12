/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#define _POSIX_C_SOURCE 200809L

#include "../pkg/project_cli.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/* The tree renderer is independently testable without starting the compiler
 * or reading project files. Stub the command's unrelated adapters. */
static Pkg mock_pkg;
static PkgLock mock_lock;
static int mock_project_load;
int pkg_load(Pkg *pkg, const char *path, PkgError *error)
{
    (void)path; (void)error;
    if (!mock_project_load)return -1;
    *pkg = mock_pkg;
    return 0;
}
int pkg_lock_load(PkgLock *lock, const char *path, PkgError *error)
{
    (void)path; (void)error;
    if (!mock_project_load)return -1;
    *lock = mock_lock;
    return 0;
}
void pkg_lock_free(PkgLock *lock) { (void)lock; }
void pkg_free(Pkg *pkg) { (void)pkg; }
static char captured[16][256];
static size_t captured_count;
int zov_run_argv(const char *path, char *const argv[])
{
    assert(strcmp(path, "test-zovc") == 0);
    captured_count = 0;
    while (argv[captured_count]) {
        assert(captured_count < 16);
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
    assert(setenv("ZOVC", "test-zovc", 1) == 0);
    out = tmpfile();
    assert(out != NULL);
    pkg_native_project_print_tree(out, &pkg, &lock, NULL);
    assert_stream(out, "sample v1.2.3\n");

    PkgLockEntry entries[3] = {{0}};
    lock.packages.items = entries;
    lock.packages.len = 3;
    strcpy(entries[0].name, "local");
    entries[0].source_type = PKG_DEP_SOURCE_PATH;
    strcpy(entries[0].path, "vendor/local");
    strcpy(entries[1].name, "remote");
    entries[1].source_type = PKG_DEP_SOURCE_GIT;
    strcpy(entries[1].git, "https://example.invalid/remote.git");
    strcpy(entries[1].commit, "0123456789abcdef");
    strcpy(entries[2].name, "archive");
    entries[2].source_type = PKG_DEP_SOURCE_URL;
    strcpy(entries[2].url, "https://example.invalid/archive.tar.gz");
    const char *package_dirs[] = {"/tmp/vendor/local", "/tmp/cache/remote",
                                  "/tmp/cache/archive"};

    out = tmpfile();
    assert(out != NULL);
    pkg_native_project_print_tree(out, &pkg, &lock, package_dirs);
    assert_stream(out,
        "sample v1.2.3\n"
        "├── local (path: /tmp/vendor/local)\n"
        "├── remote (git: https://example.invalid/remote.git @ 0123456789abcdef)\n"
        "└── archive (url: https://example.invalid/archive.tar.gz)\n");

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

    mock_pkg = pkg;
    mock_lock = lock;
    mock_project_load = 1;
    char *tree_argv[] = {"zov", "tree"};
    assert(pkg_native_project_cli(2, tree_argv) == 1);
    return 0;
}

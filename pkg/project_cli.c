/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#include "project_cli.h"
#include "pkg.h"
#include "../include/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PROJECT_ARG_CAP = 512 };

void pkg_native_project_print_tree(FILE *out, const Pkg *pkg,
                                  const PkgLock *lock,
                                  const char *const *package_dirs)
{
    fprintf(out, "%s v%s\n", pkg->name, pkg->version);
    for (size_t i = 0; i < lock->packages.len; ++i) {
        const PkgLockEntry *entry = &lock->packages.items[i];
        const char *prefix = i + 1 == lock->packages.len ? "└── " : "├── ";
        if (entry->source_type == PKG_DEP_SOURCE_GIT) {
            fprintf(out, "%s%s (git: %s @ %s)\n", prefix, entry->name,
                    entry->git, entry->commit);
        } else if (entry->source_type == PKG_DEP_SOURCE_URL) {
            fprintf(out, "%s%s (url: %s)\n", prefix, entry->name, entry->url);
        } else {
            const char *path = package_dirs ? package_dirs[i] : entry->path;
            fprintf(out, "%s%s (path: %s)\n", prefix, entry->name, path);
        }
    }
}

int pkg_native_project_check(const Pkg *pkg, const PkgLock *lock,
                             const char *const *package_dirs, int release)
{
    char *args[PROJECT_ARG_CAP];
    size_t used = 0;
    const char *compiler = getenv("ZOVC");
    if (!compiler || !*compiler)compiler = "zovc";
    args[used++] = (char *)compiler;
    args[used++] = "check";
    if (pkg->edition[0]) {
        args[used++] = "--edition";
        args[used++] = (char *)pkg->edition;
    }
    if (release)args[used++] = "--release";
    if (lock->packages.len * 3 + used + 1 > PROJECT_ARG_CAP) {
        fprintf(stderr, "zov pkg: error: too many dependencies for check\n");
        return 1;
    }
    for (size_t i = 0; i < lock->packages.len; ++i) {
        const PkgLockEntry *entry = &lock->packages.items[i];
        const char *package_dir = package_dirs ? package_dirs[i] : NULL;
        if (!package_dir || !*package_dir) {
            fprintf(stderr,
                    "zov pkg: error: resolved package directory is unavailable for '%s'\n",
                    entry->name);
            return 1;
        }
        static char package_args[PROJECT_ARG_CAP][1024];
        int n = snprintf(package_args[i], sizeof(package_args[i]), "%s=%s",
                         entry->name, package_dir);
        if (n < 0 || (size_t)n >= sizeof(package_args[i])) {
            fprintf(stderr, "zov pkg: error: package path is too long\n");
            return 1;
        }
        args[used++] = "--pkg";
        args[used++] = package_args[i];
    }
    args[used] = NULL;
    int status = zov_run_argv(compiler, args);
    if (status == 127)
        fprintf(stderr, "zov: cannot find zovc; install it and add its bin directory to PATH\n");
    else if (status < 0)
        fprintf(stderr, "zov: could not start zovc\n");
    return status < 0 ? 1 : status;
}

int pkg_native_project_cli(int argc, char **argv)
{
    int is_tree;
    Pkg pkg;
    PkgLock lock = {0};
    PkgError error;
    if (argc < 2 || !argv || !argv[1])return -1;
    is_tree = !strcmp(argv[1], "tree");
    if (!is_tree)return -1;
    if (pkg_load(&pkg, "zov.toml", &error) != 0) {
        fprintf(stderr, "zov pkg: error: cannot read or parse zov.toml\n");
        return 1;
    }
    if (pkg_lock_load(&lock, "zov.lock", &error) != 0) {
        fprintf(stderr, "zov pkg: error: %s\n",
                error.message[0] ? error.message : "cannot read zov.lock");
        pkg_free(&pkg);
        return 1;
    }
    if (!strcmp(argv[1], "tree")) {
        for (size_t i = 0; i < lock.packages.len; ++i) {
            if (lock.packages.items[i].source_type == PKG_DEP_SOURCE_PATH) {
                fprintf(stderr,
                        "zov pkg: error: tree requires resolved package directories\n");
                pkg_lock_free(&lock);
                pkg_free(&pkg);
                return 1;
            }
        }
    }
    pkg_native_project_print_tree(stdout, &pkg, &lock, NULL);
    pkg_lock_free(&lock);
    pkg_free(&pkg);
    return 0;
}

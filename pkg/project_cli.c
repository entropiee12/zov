/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "project_cli.h"
#include "pkg.h"
#include "../include/platform.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_dependency(FILE *out, const PkgLockEntry *entry,
                             const char *package_dir, const char *prefix)
{
    if (entry->source_type == PKG_DEP_SOURCE_GIT) {
        fprintf(out, "%s%s (git: %s @ %s)\n", prefix, entry->name,
                entry->git, entry->commit);
    } else if (entry->source_type == PKG_DEP_SOURCE_URL) {
        fprintf(out, "%s%s (url: %s)\n", prefix, entry->name, entry->url);
    } else {
        fprintf(out, "%s%s (path: %s)\n", prefix, entry->name, package_dir);
    }
}

static void print_children(FILE *out, const PkgLock *lock,
                           const char *const *package_dirs,
                           const char *parent_id, int *ancestor_is_last,
                           size_t depth, char *prefix)
{
    size_t child_count = 0;
    for (size_t i = 0; i < lock->packages.len; ++i)
        if (!strcmp(lock->packages.items[i].parent_id, parent_id))
            child_count++;

    size_t child_index = 0;
    for (size_t i = 0; i < lock->packages.len; ++i) {
        const PkgLockEntry *entry = &lock->packages.items[i];
        if (strcmp(entry->parent_id, parent_id))continue;
        int is_last = ++child_index == child_count;
        size_t used = 0;
        for (size_t level = 0; level < depth; ++level) {
            const char *indent = ancestor_is_last[level] ? "    " : "│   ";
            size_t indent_len = strlen(indent);
            memcpy(prefix + used, indent, indent_len);
            used += indent_len;
        }
        const char *branch = is_last ? "└── " : "├── ";
        size_t branch_len = strlen(branch);
        memcpy(prefix + used, branch, branch_len);
        used += branch_len;
        prefix[used] = '\0';
        const char *package_dir = package_dirs ? package_dirs[i] : entry->path;
        print_dependency(out, entry, package_dir, prefix);
        ancestor_is_last[depth] = is_last;
        print_children(out, lock, package_dirs, entry->id,
                       ancestor_is_last, depth + 1, prefix);
    }
}

void pkg_native_project_print_tree(FILE *out, const Pkg *pkg,
                                   const PkgLock *lock,
                                   const char *const *package_dirs)
{
    int *ancestor_is_last;
    char *prefix;
    fprintf(out, "%s v%s\n", pkg->name, pkg->version);
    if (lock->packages.len == 0)return;
    if (lock->packages.len > SIZE_MAX / sizeof(*ancestor_is_last))return;
    ancestor_is_last = calloc(lock->packages.len, sizeof(*ancestor_is_last));
    if (lock->packages.len > (SIZE_MAX - 11) / 6) {
        free(ancestor_is_last);
        return;
    }
    prefix = malloc(lock->packages.len * 6 + 11);
    if (!ancestor_is_last || !prefix) {
        free(ancestor_is_last);
        free(prefix);
        return;
    }
    print_children(out, lock, package_dirs, "root", ancestor_is_last, 0,
                   prefix);
    free(prefix);
    free(ancestor_is_last);
}

int pkg_native_project_check(const Pkg *pkg, const PkgLock *lock,
                             const char *const *package_dirs, int release)
{
    char **args = NULL;
    char **package_args = NULL;
    size_t used = 0;
    size_t arg_count;
    const char *compiler = getenv("ZOVC");
    if (!compiler || !*compiler)compiler = "zovc";
    if (lock->packages.len > (SIZE_MAX - 6) / 2) {
        fprintf(stderr, "zov pkg: error: too many dependencies for check\n");
        return 1;
    }
    arg_count = 2 + (pkg->edition[0] ? 2 : 0) + (release ? 1 : 0)
                + lock->packages.len * 2 + 1;
    if (arg_count > SIZE_MAX / sizeof(*args)) {
        fprintf(stderr, "zov pkg: error: too many dependencies for check\n");
        return 1;
    }
    args = malloc(arg_count * sizeof(*args));
    if (!args) {
        fprintf(stderr, "zov pkg: error: out of memory\n");
        return 1;
    }
    if (lock->packages.len) {
        if (lock->packages.len > SIZE_MAX / sizeof(*package_args)) {
            fprintf(stderr, "zov pkg: error: too many dependencies for check\n");
            free(args);
            return 1;
        }
        package_args = calloc(lock->packages.len, sizeof(*package_args));
        if (!package_args) {
            fprintf(stderr, "zov pkg: error: out of memory\n");
            free(args);
            return 1;
        }
    }
    args[used++] = (char *)compiler;
    args[used++] = "check";
    if (pkg->edition[0]) {
        args[used++] = "--edition";
        args[used++] = (char *)pkg->edition;
    }
    if (release)args[used++] = "--release";
    for (size_t i = 0; i < lock->packages.len; ++i) {
        const PkgLockEntry *entry = &lock->packages.items[i];
        const char *package_dir = package_dirs ? package_dirs[i] : NULL;
        if (!package_dir || !*package_dir) {
            fprintf(stderr,
                    "zov pkg: error: resolved package directory is unavailable for '%s'\n",
                    entry->name);
            goto done;
        }
        size_t name_len = strlen(entry->name);
        size_t dir_len = strlen(package_dir);
        if (dir_len > SIZE_MAX - 2 || name_len > SIZE_MAX - dir_len - 2) {
            fprintf(stderr, "zov pkg: error: package path is too long\n");
            goto done;
        }
        package_args[i] = malloc(name_len + dir_len + 2);
        if (!package_args[i]) {
            fprintf(stderr, "zov pkg: error: out of memory\n");
            goto done;
        }
        (void)snprintf(package_args[i], name_len + dir_len + 2, "%s=%s",
                       entry->name, package_dir);
        args[used++] = (char *)"--pkg";
        args[used++] = package_args[i];
    }
    args[used] = NULL;
    int status = zov_run_argv(compiler, args);
    if (status == 127)
        fprintf(stderr, "zov: cannot find zovc; install it and add its bin directory to PATH\n");
    else if (status < 0)
        fprintf(stderr, "zov: could not start zovc\n");
    if (status < 0)status = 1;
    for (size_t i = 0; i < lock->packages.len; ++i)
        free(package_args[i]);
    free(package_args);
    free(args);
    return status;
done:
    for (size_t i = 0; i < lock->packages.len; ++i)
        free(package_args[i]);
    free(package_args);
    free(args);
    return 1;
}

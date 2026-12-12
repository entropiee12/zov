/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "build_run_cli.h"
#include "../include/platform.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *join_run_args(int argc, const char *const *argv)
{
    size_t length = 1;
    char *joined;
    size_t at = 0;
    if (argc <= 0)return NULL;
    if (!argv)return NULL;
    for (int i = 0; i < argc; ++i) {
        size_t arg_len;
        if (!argv[i])return NULL;
        arg_len = strlen(argv[i]);
        if (arg_len > SIZE_MAX - length - (i > 0 ? 1u : 0u))return NULL;
        length += arg_len + (i > 0 ? 1u : 0u);
    }
    if (length == SIZE_MAX)return NULL;
    joined = malloc(length + 1);
    if (!joined)return NULL;
    joined[at++] = ' ';
    for (int i = 0; i < argc; ++i) {
        size_t arg_len = strlen(argv[i]);
        if (i > 0)joined[at++] = ' ';
        memcpy(joined + at, argv[i], arg_len);
        at += arg_len;
    }
    joined[at] = '\0';
    return joined;
}

int pkg_native_build_run(const char *command, const Pkg *pkg,
                         const PkgLock *lock,
                         const char *const *package_dirs, int release,
                         int run_argc, const char *const *run_argv)
{
    char **args = NULL;
    char **package_args = NULL;
    char *joined_run_args = NULL;
    const char *compiler;
    size_t used = 0, arg_count, base_count;
    int result = 1;
    if (!command || (strcmp(command, "build") && strcmp(command, "run"))) {
        fprintf(stderr, "zov pkg: error: expected build or run command\n");
        return 1;
    }
    if (!pkg || !lock) {
        fprintf(stderr, "zov pkg: error: missing resolved package state\n");
        return 1;
    }
    if (!strcmp(command, "run")
        && (run_argc < 0 || (run_argc > 0 && !run_argv))) {
        fprintf(stderr, "zov pkg: error: invalid run arguments\n");
        return 1;
    }
    compiler = getenv("ZOVC");
    if (!compiler || !*compiler)compiler = "zovc";
    base_count = 2 + (pkg->edition[0] ? 2 : 0) + (release ? 1 : 0)
                 + (!strcmp(command, "run") && run_argc > 0 ? 1 : 0) + 1;
    if (lock->packages.len > (SIZE_MAX - base_count) / 2) {
        fprintf(stderr, "zov pkg: error: too many dependencies for %s\n",
                command);
        return 1;
    }
    arg_count = base_count + lock->packages.len * 2;
    if (arg_count > SIZE_MAX / sizeof(*args)) {
        fprintf(stderr, "zov pkg: error: too many dependencies for %s\n",
                command);
        return 1;
    }
    args = malloc(arg_count * sizeof(*args));
    if (!args) {
        fprintf(stderr, "zov pkg: error: out of memory\n");
        return 1;
    }
    args[used++] = (char *)compiler;
    args[used++] = (char *)command;
    if (pkg->edition[0]) {
        args[used++] = "--edition";
        args[used++] = (char *)pkg->edition;
    }
    if (release)args[used++] = "--release";
    if (lock->packages.len) {
        if (lock->packages.len > SIZE_MAX / sizeof(*package_args)) {
            fprintf(stderr, "zov pkg: error: too many dependencies for %s\n",
                    command);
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
    for (size_t i = 0; i < lock->packages.len; ++i) {
        const PkgLockEntry *entry = &lock->packages.items[i];
        const char *package_dir = package_dirs ? package_dirs[i] : NULL;
        size_t name_len = strlen(entry->name);
        size_t dir_len;
        if (!package_dir || !*package_dir) {
            fprintf(stderr,
                    "zov pkg: error: resolved package directory is unavailable for '%s'\n",
                    entry->name);
            goto done;
        }
        dir_len = strlen(package_dir);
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
    if (!strcmp(command, "run") && run_argc > 0) {
        joined_run_args = join_run_args(run_argc, run_argv);
        if (!joined_run_args) {
            fprintf(stderr, "zov pkg: error: cannot assemble run arguments\n");
            goto done;
        }
        args[used++] = joined_run_args;
    }
    args[used] = NULL;
    result = zov_run_argv(compiler, args);
    if (result == 127)
        fprintf(stderr,
                "zov: cannot find zovc; install it and add its bin directory to PATH\n");
    else if (result < 0) {
        fprintf(stderr, "zov: could not start zovc\n");
        result = 1;
    }
done:
    if (package_args) {
        for (size_t i = 0; i < lock->packages.len; ++i)
            free(package_args[i]);
    }
    free(package_args);
    free(joined_run_args);
    free(args);
    return result;
}

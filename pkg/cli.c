/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "cli.h"
#include "git.h"
#include "platform.h"

#include <errno.h>
#include <sys/stat.h>

typedef struct FetchContext {
    PkgLock prior;
    int prior_loaded;
    int offline;
    char cache_root[4096];
} FetchContext;

static int cli_error(PkgError *error, PkgErrorCode code, const char *message)
{
    memset(error, 0, sizeof(*error));
    error->code = code;
    snprintf(error->message, sizeof(error->message), "%s", message);
    return -1;
}

static int cache_root(FetchContext *ctx, PkgError *error)
{
    const char *home = getenv("ZOV_HOME");
    const char *suffix = "/cache/native-git";
    char cwd[4096];
    int n;
    if (!home || !*home) {
        home = getenv("HOME");
        suffix = "/.zov/cache/native-git";
        if (!home || !*home) {
#ifdef _WIN32
            home = getenv("TEMP");
            if (!home || !*home)home = ".";
#else
            home = "/tmp";
#endif
        }
    }
    if (zov_path_is_absolute(home)) {
        n = snprintf(ctx->cache_root, sizeof(ctx->cache_root), "%s%s", home, suffix);
    } else {
        if (!zov_realpath(".", cwd))
            return cli_error(error, PKG_ERROR_IO, "cannot resolve working directory");
        n = snprintf(ctx->cache_root, sizeof(ctx->cache_root), "%s/%s%s", cwd, home, suffix);
    }
    if (n < 0 || (size_t)n >= sizeof(ctx->cache_root))
        return cli_error(error, PKG_ERROR_VALUE, "Git cache path is too long");
    return 0;
}

static int fetch_git(const PkgDep *dep, const char *parent_id,
                     const char *dependency_id, const char *declaring_dir,
                     char *package_dir, size_t package_dir_cap,
                     char *commit, size_t commit_cap, void *context,
                     PkgError *error)
{
    FetchContext *ctx = context;
    const char *pin = NULL;
    (void)declaring_dir;
    if (dep->source_type != PKG_DEP_SOURCE_GIT)
        return cli_error(error, PKG_ERROR_VALUE,
                         "native fetch and lock support path and Git dependencies");
    if (!ctx->prior_loaded) {
        struct stat st;
        if (stat("zov.lock", &st) == 0) {
            if (!S_ISREG(st.st_mode))
                return cli_error(error, PKG_ERROR_IO, "zov.lock must be a regular file");
            if (pkg_lock_load(&ctx->prior, "zov.lock", error) != 0)return -1;
        } else if (errno != ENOENT) {
            return cli_error(error, PKG_ERROR_IO, "cannot inspect zov.lock");
        }
        if (cache_root(ctx, error) != 0)return -1;
        ctx->prior_loaded = 1;
    }
    if (ctx->prior.schema_version == 1) {
        for (size_t i = 0; i < ctx->prior.packages.len; i++) {
            const PkgLockEntry *entry = &ctx->prior.packages.items[i];
            if (entry->source_type == PKG_DEP_SOURCE_GIT
                && !strcmp(entry->parent_id, parent_id)
                && !strcmp(entry->id, dependency_id)
                && !strcmp(entry->git, dep->git)
                && !strcmp(entry->rev, dep->rev)) {
                pin = entry->commit;
                break;
            }
        }
    }
    return pkg_git_fetch(dep, ctx->cache_root, pin, ctx->offline,
                         package_dir, package_dir_cap, commit, commit_cap, error);
}

int pkg_native_fetch_lock(int argc, char **argv)
{
    struct stat st;
    PkgLock lock = {0};
    FetchContext ctx = {0};
    PkgError error;
    int result = 1;

    if (argc < 2 || (strcmp(argv[1], "fetch") && strcmp(argv[1], "lock")))
        return -1;
    for (int i = 2; i < argc; ++i) {
        if (!strcmp(argv[i], "--offline"))ctx.offline = 1;
        else {
            fprintf(stderr, "usage: zov pkg %s [--offline]\n", argv[1]);
            return 1;
        }
    }
    if (stat("zov.toml", &st) != 0 && errno == ENOENT)return -1;

    if (pkg_resolve("zov.toml", fetch_git, &ctx, &lock, &error) != 0
        || pkg_lock_write_atomic(&lock, "zov.lock", &error) != 0) {
        fprintf(stderr, "zov pkg: error: %s\n", error.message);
    } else {
        printf("zov pkg: resolved %zu dependencies, updated zov.lock\n",
               lock.packages.len);
        result = 0;
    }
    pkg_lock_free(&lock);
    pkg_lock_free(&ctx.prior);
    return result;
}

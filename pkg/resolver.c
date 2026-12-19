/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "pkg.h"
#include "platform.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>

enum { PKG_RESOLVE_MAX_DEPTH = 128, PKG_RESOLVE_PATH_CAP = 1024 };

typedef struct ResolveContext {
    PkgLock *lock;
    PkgResolveFetchFn fetch;
    void *fetch_context;
    PkgError *error;
    char (*active_dirs)[PKG_RESOLVE_PATH_CAP];
    size_t active_count;
    const char *const *omit;
    size_t omit_count;
} ResolveContext;

static void resolve_error(PkgError *error, PkgErrorCode code, size_t line,
                          const char *fmt, ...)
{
    if (!error)return;
    error->code = code;
    error->line = line;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(error->message, sizeof(error->message), fmt, ap);
    va_end(ap);
}

static int copy_checked(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap)return 0;
    memcpy(dst, src, n + 1);
    return 1;
}

static int append_path(char *dst, size_t cap, const char *base,
                       const char *relative)
{
    int n = snprintf(dst, cap, "%s/%s", base, relative);
    return n >= 0 && (size_t)n < cap;
}

static int canonical_dir(const char *declaring_dir, const char *requested,
                         char *out, size_t cap)
{
    char joined[PKG_RESOLVE_PATH_CAP];
    if (zov_path_is_absolute(requested)) {
        if (!copy_checked(joined, sizeof(joined), requested))return 0;
    } else if (!append_path(joined, sizeof(joined), declaring_dir, requested)) {
        return 0;
    }
    char resolved[PKG_RESOLVE_PATH_CAP];
    if (!zov_realpath(joined, resolved))return 0;
    return copy_checked(out, cap, resolved);
}

static int valid_hex(const char *value, size_t expected_a, size_t expected_b)
{
    size_t n = strlen(value);
    if (n != expected_a && n != expected_b)return 0;
    for (size_t i = 0; i < n; i++)
        if (!isxdigit((unsigned char)value[i]))return 0;
    return 1;
}

static int validate_sha256(const char *value)
{
    return valid_hex(value, 64, 64);
}

static int resolve_manifest(ResolveContext *ctx, const Pkg *pkg,
                            const char *parent_id);

static int append_resolved(ResolveContext *ctx, const Pkg *declaring,
                           const char *parent_id, const PkgDep *dep,
                           char *child_dir, char *commit)
{
    char id[128];
    int id_len = snprintf(id, sizeof(id), "%s/%s", parent_id, dep->name);
    if (id_len < 0 || (size_t)id_len >= sizeof(id)) {
        resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                      "dependency identity exceeds the lockfile limit: %s",
                      dep->name);
        return 0;
    }

    if (dep->source_type == PKG_DEP_SOURCE_PATH) {
        if (!dep->path[0] || zov_path_is_absolute(dep->path)) {
            resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                          "path dependency '%s' must use a nonempty relative path",
                          dep->name);
            return 0;
        }
        if (!canonical_dir(declaring->dir, dep->path, child_dir,
                           PKG_RESOLVE_PATH_CAP)) {
            resolve_error(ctx->error, PKG_ERROR_IO, 0,
                          "cannot resolve path dependency '%s' from '%s': %s",
                          dep->name, declaring->dir, strerror(errno));
            return 0;
        }
    } else {
        if (dep->source_type == PKG_DEP_SOURCE_GIT && !dep->git[0]) {
            resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                          "Git dependency '%s' requires a nonempty repository URL",
                          dep->name);
            return 0;
        }
        if (dep->source_type == PKG_DEP_SOURCE_URL && !dep->url[0]) {
            resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                          "URL dependency '%s' requires a nonempty URL",
                          dep->name);
            return 0;
        }
        if (dep->source_type == PKG_DEP_SOURCE_URL
            && !validate_sha256(dep->sha256)) {
            resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                          "URL dependency '%s' requires a 64-digit SHA-256",
                          dep->name);
            return 0;
        }
        if (!ctx->fetch) {
            resolve_error(ctx->error, PKG_ERROR_IO, 0,
                          "dependency '%s' requires a package fetch adapter",
                          dep->name);
            return 0;
        }
        child_dir[0] = '\0';
        commit[0] = '\0';
        if (ctx->fetch(dep, parent_id, id, declaring->dir, child_dir,
                       PKG_RESOLVE_PATH_CAP, commit, 128,
                       ctx->fetch_context, ctx->error) != 0) {
            if (ctx->error->code == PKG_ERROR_NONE)
                resolve_error(ctx->error, PKG_ERROR_IO, 0,
                              "fetch adapter failed for dependency '%s'",
                              dep->name);
            return 0;
        }
        child_dir[PKG_RESOLVE_PATH_CAP - 1] = '\0';
        commit[127] = '\0';
        if (!child_dir[0]) {
            resolve_error(ctx->error, PKG_ERROR_IO, 0,
                          "fetch adapter returned no package directory for '%s'",
                          dep->name);
            return 0;
        }
        if (dep->source_type == PKG_DEP_SOURCE_GIT
            && !valid_hex(commit, 40, 64)) {
            resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                          "fetch adapter returned no immutable Git commit for '%s'",
                          dep->name);
            return 0;
        }
        char resolved[PKG_RESOLVE_PATH_CAP];
        if (!canonical_dir(declaring->dir, child_dir, resolved,
                           sizeof(resolved))
            || !copy_checked(child_dir, PKG_RESOLVE_PATH_CAP, resolved)) {
            resolve_error(ctx->error, PKG_ERROR_IO, 0,
                          "cannot resolve fetched package directory for '%s'",
                          dep->name);
            return 0;
        }
    }

    PkgLockEntry entry;
    memset(&entry, 0, sizeof(entry));
    if (!copy_checked(entry.id, sizeof(entry.id), id)
        || !copy_checked(entry.parent_id, sizeof(entry.parent_id), parent_id)
        || !copy_checked(entry.name, sizeof(entry.name), dep->name)
        || !copy_checked(entry.resolved_dir, sizeof(entry.resolved_dir),
                         child_dir)) {
        resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                      "dependency fields or resolved path exceed the limit: %s",
                      dep->name);
        return 0;
    }
    entry.source_type = dep->source_type;
    switch (dep->source_type) {
    case PKG_DEP_SOURCE_PATH:
        if (!copy_checked(entry.path, sizeof(entry.path), dep->path)) {
            resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                          "path exceeds the lockfile limit for '%s'",
                          dep->name);
            return 0;
        }
        break;
    case PKG_DEP_SOURCE_GIT:
        if (!copy_checked(entry.git, sizeof(entry.git), dep->git)
            || !copy_checked(entry.rev, sizeof(entry.rev), dep->rev)
            || !copy_checked(entry.commit, sizeof(entry.commit), commit)) {
            resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                          "Git fields exceed the lockfile limit for '%s'",
                          dep->name);
            return 0;
        }
        break;
    case PKG_DEP_SOURCE_URL:
        if (!pkg_lock_redact_url(dep->url, entry.url, sizeof(entry.url))
            || !copy_checked(entry.sha256, sizeof(entry.sha256), dep->sha256)) {
            resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                          "URL fields exceed the lockfile limit for '%s'",
                          dep->name);
            return 0;
        }
        break;
    default:
        resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                      "dependency '%s' has no supported source", dep->name);
        return 0;
    }

    char manifest_path[PKG_RESOLVE_PATH_CAP];
    if (!append_path(manifest_path, sizeof(manifest_path), child_dir,
                     "zov.toml")) {
        resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                      "manifest path is too long for dependency '%s'",
                      dep->name);
        return 0;
    }
    Pkg child;
    PkgError child_error;
    if (pkg_load(&child, manifest_path, &child_error) != 0) {
        *ctx->error = child_error;
        return 0;
    }
    char expected_dir[PKG_RESOLVE_PATH_CAP];
    zov_path_dirname(manifest_path, expected_dir, sizeof(expected_dir));
    if (strcmp(child.dir, expected_dir) != 0) {
        pkg_free(&child);
        resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                      "manifest directory exceeds the package API limit for '%s'",
                      dep->name);
        return 0;
    }
    if (!copy_checked(entry.version, sizeof(entry.version), child.version)) {
        pkg_free(&child);
        resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                      "package version exceeds the lockfile limit for '%s'",
                      dep->name);
        return 0;
    }

    for (size_t i = 0; i < ctx->active_count; i++) {
        if (strcmp(ctx->active_dirs[i], child_dir) == 0) {
            pkg_free(&child);
            resolve_error(ctx->error, PKG_ERROR_CONFLICT, 0,
                          "dependency cycle detected at '%s'", child_dir);
            return 0;
        }
    }

    da_push(&ctx->lock->packages, entry);
    if (ctx->active_count >= PKG_RESOLVE_MAX_DEPTH) {
        pkg_free(&child);
        resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                      "dependency graph exceeds maximum depth (%d)",
                      PKG_RESOLVE_MAX_DEPTH);
        return 0;
    }
    if (!copy_checked(ctx->active_dirs[ctx->active_count],
                      PKG_RESOLVE_PATH_CAP, child_dir)) {
        pkg_free(&child);
        resolve_error(ctx->error, PKG_ERROR_VALUE, 0,
                      "dependency path exceeds resolver limit: %s", child_dir);
        return 0;
    }
    ctx->active_count++;
    int ok = resolve_manifest(ctx, &child, entry.id);
    ctx->active_count--;
    pkg_free(&child);
    return ok;
}

static int resolve_manifest(ResolveContext *ctx, const Pkg *pkg,
                            const char *parent_id)
{
    for (size_t i = 0; i < pkg->deps.len; i++) {
        size_t j;
        for (j = 0; j < ctx->omit_count; ++j)
            if (!strcmp(pkg->deps.items[i].name, ctx->omit[j]))break;
        if (j < ctx->omit_count)continue;
        char child_dir[PKG_RESOLVE_PATH_CAP];
        char commit[128] = "";
        memset(child_dir, 0, sizeof(child_dir));
        if (!append_resolved(ctx, pkg, parent_id, &pkg->deps.items[i],
                             child_dir, commit))
            return 0;
    }
    return 1;
}

int pkg_resolve_except(const char *manifest_path, PkgResolveFetchFn fetch,
                       void *context, const char *const *omit, size_t omit_count,
                       PkgLock *lock, PkgError *error)
{
    PkgError local_error;
    PkgLock result;
    char (*active_dirs)[PKG_RESOLVE_PATH_CAP];
    char root_manifest[PKG_RESOLVE_PATH_CAP];
    char root_dir[PKG_RESOLVE_PATH_CAP];
    Pkg root;
    ResolveContext ctx;
    memset(&local_error, 0, sizeof(local_error));
    memset(&result, 0, sizeof(result));
    if (!error)error = &local_error;
    else memset(error, 0, sizeof(*error));
    if (!manifest_path || !lock || (omit_count && !omit)) {
        resolve_error(error, PKG_ERROR_VALUE, 0,
                      "manifest path and empty lock output are required");
        return -1;
    }
    if (lock->schema_version != 0 || lock->packages.items != NULL
        || lock->packages.len != 0 || lock->packages.cap != 0) {
        resolve_error(error, PKG_ERROR_VALUE, 0,
                      "lock output must be initialized and empty");
        return -1;
    }
    if (!zov_realpath(manifest_path, root_manifest)) {
        resolve_error(error, PKG_ERROR_IO, 0,
                      "cannot resolve root manifest '%s': %s",
                      manifest_path, strerror(errno));
        return -1;
    }
    zov_path_dirname(root_manifest, root_dir, sizeof(root_dir));
    if (pkg_load(&root, root_manifest, error) != 0)return -1;
    if (strcmp(root.dir, root_dir) != 0) {
        pkg_free(&root);
        resolve_error(error, PKG_ERROR_VALUE, 0,
                      "root manifest directory exceeds the package API limit");
        return -1;
    }
    active_dirs = calloc(PKG_RESOLVE_MAX_DEPTH,
                         sizeof(*active_dirs));
    if (!active_dirs) {
        pkg_free(&root);
        resolve_error(error, PKG_ERROR_MEMORY, 0,
                      "cannot allocate dependency resolver state");
        return -1;
    }
    result.schema_version = 1;
    memset(&ctx, 0, sizeof(ctx));
    ctx.lock = &result;
    ctx.fetch = fetch;
    ctx.fetch_context = context;
    ctx.error = error;
    ctx.active_dirs = active_dirs;
    ctx.active_count = 1;
    ctx.omit = omit;
    ctx.omit_count = omit_count;
    copy_checked(ctx.active_dirs[0], PKG_RESOLVE_PATH_CAP, root_dir);
    int ok = resolve_manifest(&ctx, &root, "root");
    pkg_free(&root);
    free(active_dirs);
    if (!ok) {
        pkg_lock_free(&result);
        return -1;
    }
    *lock = result;
    return 0;
}

int pkg_resolve(const char *manifest_path, PkgResolveFetchFn fetch,
                void *context, PkgLock *lock, PkgError *error)
{
    return pkg_resolve_except(manifest_path, fetch, context, NULL, 0, lock, error);
}

int pkg_lock_validate_compiler_aliases(const PkgLock *lock, PkgError *error)
{
    if (error)memset(error, 0, sizeof(*error));
    if (!lock) {
        resolve_error(error, PKG_ERROR_VALUE, 0,
                      "resolved dependency graph is required");
        return -1;
    }
    for (size_t i = 0; i < lock->packages.len; ++i) {
        const PkgLockEntry *entry = &lock->packages.items[i];
        if (!entry->resolved_dir[0])continue;
        for (size_t j = 0; j < i; ++j) {
            const PkgLockEntry *prior = &lock->packages.items[j];
            if (strcmp(entry->name, prior->name) == 0
                && prior->resolved_dir[0]
                && strcmp(entry->resolved_dir, prior->resolved_dir) != 0) {
                resolve_error(error, PKG_ERROR_CONFLICT, 0,
                              "dependency alias '%s' resolves to distinct packages '%s' and '%s'; the compiler accepts only one directory per alias",
                              entry->name, prior->id, entry->id);
                return -1;
            }
        }
    }
    return 0;
}

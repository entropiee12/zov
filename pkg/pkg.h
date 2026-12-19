/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef ZOV_PKG_H
#define ZOV_PKG_H

#include "common.h"

typedef enum PkgDepSource {
    PKG_DEP_SOURCE_UNSPECIFIED = 0,
    PKG_DEP_SOURCE_PATH,
    PKG_DEP_SOURCE_GIT,
    PKG_DEP_SOURCE_URL,
} PkgDepSource;

typedef struct PkgDep {
    char name[128];
    PkgDepSource source_type;
    char path[512];
    char git[512];
    char rev[64];
    char url[512];
    char sha256[128];
} PkgDep;

typedef struct PkgLockEntry {
    char id[128];
    char parent_id[128]; /* "root" for direct dependencies */
    char name[128];
    char version[64]; /* informational only; never a source identity */
    PkgDepSource source_type;
    char path[512]; /* path relative to the declaring package manifest */
    char git[512];
    char rev[128]; /* optional requested selector */
    char commit[128]; /* immutable resolved Git commit */
    char url[512];
    char sha256[65]; /* required for URL sources */
    char legacy_checksum[32]; /* opaque legacy value; not an integrity hash */
    char legacy_cached_path[512]; /* migration-only metadata */
    char resolved_dir[1024]; /* transient package directory; never serialized */
} PkgLockEntry;

typedef struct PkgLock {
    unsigned int schema_version;
    DA(PkgLockEntry) packages;
} PkgLock;

typedef struct Pkg {
    char name[128];
    char version[64];
    char edition[64];
    char min_zovc[64];
    char entry[256];
    int freestanding;  /* [package] freestanding = true: bare-metal build */
    DA(PkgDep) deps;
    DA(char *) links;        /* [c-libraries] links, malloc'd strings */
    DA(char *) include_dirs;  /* malloc'd strings */
    char dir[512]; /* directory containing zov.toml */
} Pkg;

typedef enum PkgErrorCode {
    PKG_ERROR_NONE = 0,
    PKG_ERROR_IO,
    PKG_ERROR_MEMORY,
    PKG_ERROR_SYNTAX,
    PKG_ERROR_VALUE,
    PKG_ERROR_DUPLICATE,
    PKG_ERROR_CONFLICT,
} PkgErrorCode;

typedef struct PkgError {
    PkgErrorCode code;
    size_t line;
    char message[256];
} PkgError;

typedef int (*PkgResolveFetchFn)(const PkgDep *dependency,
                                 const char *parent_id,
                                 const char *dependency_id,
                                 const char *declaring_dir,
                                 char *package_dir, size_t package_dir_cap,
                                 char *commit, size_t commit_cap,
                                 void *context, PkgError *error);

/* error may be NULL. Returns 0 on success; manifest I/O and parse errors return. */
int pkg_load(Pkg *p, const char *toml_path, PkgError *error);
PkgDep *pkg_find_dep(Pkg *p, const char *name);
void pkg_free(Pkg *p);

/* Initialize PkgLock to zero before first load. Free it before reusing it.
 * Reads canonical lock version 1 and supported legacy lock records. */
int pkg_lock_load(PkgLock *lock, const char *path, PkgError *error);
/* Validate and atomically replace path with canonical lock version 1. */
int pkg_lock_write_atomic(const PkgLock *lock, const char *path,
                          PkgError *error);
/* Produces a lock-safe URL with userinfo, query and fragment removed. */
int pkg_lock_redact_url(const char *url, char *out, size_t out_cap);
void pkg_lock_free(PkgLock *lock);

/* Resolve a manifest into lock version 1 records. Local path dependencies are
 * read directly. For Git and URL dependencies, fetch receives stable parent
 * and dependency IDs, must materialize the package and return its directory;
 * Git callbacks must return the exact checked-out commit and URL callbacks
 * must verify the declared SHA-256. Initialize lock to zero before calling;
 * free it before reusing it. */
int pkg_resolve(const char *manifest_path, PkgResolveFetchFn fetch,
                void *context, PkgLock *lock, PkgError *error);
/* Resolve while omitting aliases supplied directly by the compiler. */
int pkg_resolve_except(const char *manifest_path, PkgResolveFetchFn fetch,
                       void *context, const char *const *omit, size_t omit_count,
                       PkgLock *lock, PkgError *error);
/* Compiler --pkg aliases are flat. Reject resolved graphs where one alias
 * would have to select between distinct package directories. */
int pkg_lock_validate_compiler_aliases(const PkgLock *lock, PkgError *error);

#endif /* ZOV_PKG_H */

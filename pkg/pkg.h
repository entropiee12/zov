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

/* Returns 0 on success; manifest dir is recorded for path resolution. */
int pkg_load(Pkg *p, const char *toml_path);
PkgDep *pkg_find_dep(Pkg *p, const char *name);
void pkg_free(Pkg *p);

#endif /* ZOV_PKG_H */

/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef ZOV_CIMPORT_H
#define ZOV_CIMPORT_H

#include "ast.h"

typedef enum CMemberKind { CM_FN, CM_CONST, CM_TYPE } CMemberKind;

typedef struct CMember {
    const char *name;
    CMemberKind kind;
    Type *ret;       /* CM_FN return or CM_CONST type */
    TypeList params; /* CM_FN parameter types (fixed part) */
    int variadic;
} CMember;

typedef struct CHeader {
    DA(CMember) members;
} CHeader;

/* Preprocesses via `cc -E -P -dD` and extracts declarations; angle
 * selects <h> vs "h" include form. Returns NULL on preprocessor failure. */
CHeader *cimport_header(const char *path, int angle);

/* extra -I dirs for header extraction (from [c-libraries]) */
void cimport_add_include_dir(const char *dir);
CMember *cimport_find(CHeader *h, const char *name);

#endif /* ZOV_CIMPORT_H */

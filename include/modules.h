/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef ZOV_MODULES_H
#define ZOV_MODULES_H

#include "ast.h"

/* Resolves use std::<mod> / use <local>::<mod> imports, parses them
 * recursively, and merges their exported decls into prog. */
struct Pkg;
void modules_load(Program *prog, const char *main_file, struct Pkg *pkg);

/* Locate the standard library root for C compatibility headers. */
int modules_std_root(char *out, size_t cap);

/* True when the module path names a loadable .zov file. */
int zov_module_exists(const char *path);

#endif /* ZOV_MODULES_H */

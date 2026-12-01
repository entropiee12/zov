/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef ZOV_CODEGEN_H
#define ZOV_CODEGEN_H

#include "ast.h"

/* Returns a heap buffer of ISO C99 text; caller frees. */
char *codegen_generate(Program *prog);
char *codegen_generate_mode(Program *prog, int test_mode);

#endif /* ZOV_CODEGEN_H */

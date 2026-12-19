/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_NATIVE_LOWER_H
#define ZOV_NATIVE_LOWER_H

#include "ast.h"
#include "native_ir.h"

typedef struct {
    Span span;
    const char *message;
} NirLowerError;

/* Lower a proven nonescaping fixed array in a checked function. On success
* the caller owns block->instructions. On failure outputs are unchanged. */
bool nir_lower_storage(const Program *program, const Decl *fn,
                       NirBlock *block, size_t *slots);

/* Accepts the output of semantic and borrow checking. On success, the caller
 * owns the IR and must release it with nir_lower_free. On failure, out is empty.
 * Pass an empty output or an output that has already been freed. */
bool nir_lower_checked(const Program *program, NirProgram *out, NirLowerError *error);
void nir_lower_free(NirProgram *program);

#endif

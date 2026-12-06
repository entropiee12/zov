/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_NATIVE_AARCH64_H
#define ZOV_NATIVE_AARCH64_H

#include "native_ir.h"

typedef struct {
    size_t offset; /* Offset of the BL instruction from the function start. */
    size_t callee;
    const char *external_name;
} NirAArch64Call;

bool nir_aarch64_emit_program_with_relocations(
    const NirProgram *program, uint8_t **bytes, size_t *length,
    NirNativeFunction **functions, NirNativeRelocation **relocations,
    size_t *relocation_count, NirError *error);

#endif

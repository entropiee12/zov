/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_NATIVE_X86_H
#define ZOV_NATIVE_X86_H
#include "native_ir.h"

typedef struct {
    size_t offset; /* Offset of the rel32 field from the function start. */
    size_t callee; /* Function index in the verified IR program. */
    const char *external_name; /* Non-NULL when the call needs an ELF relocation. */
} NirX86Call;

/* The caller owns both returned allocations. Call displacements are zero
 * until a linker resolves the recorded targets. Outputs are cleared on failure. */
bool nir_x86_emit_relocatable(const NirProgram *program, size_t index,
                              uint8_t **bytes, size_t *length,
                              NirX86Call **calls, size_t *call_count,
                              NirError *error);

typedef struct {
    size_t offset;
    size_t length;
} NirX86Function;

typedef struct {
    size_t offset; /* Offset of the rel32 field from the start of .text. */
    const char *symbol;
} NirX86Relocation;

/* Lay out all functions in IR order and resolve internal calls. The caller
 * owns both allocations. Function entries correspond to the IR's names and
 * visibility. Outputs are cleared on failure. */
bool nir_x86_emit_program_with_relocations(
    const NirProgram *program, uint8_t **bytes, size_t *length,
    NirX86Function **functions, NirX86Relocation **relocations,
    size_t *relocation_count, NirError *error);

/* Compatibility entry point for programs that only call local functions. */
bool nir_x86_emit_program(const NirProgram *program, uint8_t **bytes,
                          size_t *length, NirX86Function **functions,
                          NirError *error);

/* For functions without calls. On success the caller owns the returned function bytes (free with free). */
bool nir_x86_emit(const NirProgram *program, size_t index, uint8_t **bytes,
                  size_t *length, NirError *error);
#endif

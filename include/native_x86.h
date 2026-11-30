#ifndef ZOV_NATIVE_X86_H
#define ZOV_NATIVE_X86_H
#include "native_ir.h"

/* On success the caller owns the returned function bytes (free with free). */
bool nir_x86_emit(const NirProgram *program, size_t index, uint8_t **bytes,
                  size_t *length, NirError *error);
#endif

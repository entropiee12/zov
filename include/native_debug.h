/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_NATIVE_DEBUG_H
#define ZOV_NATIVE_DEBUG_H

#include "native_ir.h"

bool native_debug_assemble_object(const NirProgram *program,
                                  const uint8_t *text, size_t text_length,
                                  const NirNativeFunction *functions,
                                  const NirNativeRelocation *relocations,
                                  size_t relocation_count,
                                  const char *object_path);

#endif
